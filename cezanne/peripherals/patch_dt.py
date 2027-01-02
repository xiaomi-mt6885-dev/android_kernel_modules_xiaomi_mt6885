#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Prepare a copy of the Cezanne base or merged tree. Keep the source untouched."""
import argparse
from pathlib import Path
import re
import subprocess as sp
import tempfile

PWM = '/pwm@11006000'
IR = '/irtx_pwm'
MOTOR = '/drv8846@0'
I2C = '/i2c6@11F01000'
NFC = I2C + '/nxp@28'
FSA = '/i2c9@11CB1000/fsa4480@42'
CONNECTOR = '/i2c5@11F00000/usb_type_c@4e/connector'


def patch(dt, *, ir=False, motor=False, nfc=False, fsa=False):
    def get(node, key, typ='x'):
        return sp.check_output(['fdtget', '-t', typ, dt, node, key], text=True).strip()

    def check(node, key, expected):
        actual = get(node, key, 's' if isinstance(expected, str) else 'x')
        if not isinstance(expected, str):
            actual = [int(x, 16) for x in actual.split()]
        if actual != expected:
            raise ValueError(f'{node} {key} mismatch {actual!r} != {expected!r}')

    def put(node, key, *values):
        string = isinstance(values[0], str)
        sp.check_call(['fdtput', '-t', 's' if string else 'u', dt, node, key,
                       *map(str, values)])
        check(node, key, ' '.join(values) if string else list(values))

    def exists(node):
        return sp.run(['fdtget', '-p', dt, node], capture_output=True).returncode == 0

    if 'xiaomi,cezanne' not in get('/', 'compatible', 's').split():
        raise ValueError('unexpected board')
    if ir or motor or fsa:
        tree = sp.check_output(['dtc', '-q', '-I', 'dtb', '-O', 'dts', dt], text=True)
        ids = [int(x, 16) for x in re.findall(r'^\s*(?:linux,)?phandle = <(0x[\da-f]+)>;', tree, re.M)]
        new_ph = max(ids) + 1
        if not 0 < new_ph < 0xfffffffd:
            raise ValueError('phandle space exhausted')
    if fsa:
        # Opt in only: a missing mux would otherwise defer the entire TCPM.
        check(CONNECTOR, 'compatible', 'usb-c-connector')
        check('/aliases', 'i2c9', '/i2c9@11CB1000')
        if exists(FSA):
            check(FSA, 'compatible', 'mediatek,fsa4480-audioswitch')
            check(FSA, 'reg', [0x42])
        else:
            check('/__symbols__', 'i2c9', '/i2c9@11CB1000')
            sp.check_call(['fdtput', '-c', dt, FSA])
        if exists(FSA + '/port') or exists(CONNECTOR + '/port'):
            raise ValueError('unexpected existing port')
        sp.check_call(['fdtput', dt, FSA, 'mode-switch'])
        for idx, root in enumerate([FSA, CONNECTOR]):
            ep = root + '/port/endpoint'
            sp.check_call(['fdtput', '-cp', dt, ep])
            put(ep, 'phandle', new_ph + idx)
            put(ep, 'remote-endpoint', new_ph + (1 - idx))
        new_ph += 2
    if ir or motor:
        check(PWM, 'reg', [0, 0x11006000, 0, 0x1000])
        check(PWM, 'compatible', 'mediatek,pwm')
        fields = sp.check_output(['fdtget', '-p', dt, PWM], text=True).split()
        ph = int(get(PWM, 'phandle'), 16) if 'phandle' in fields else new_ph
        if not 0 < ph < 0xffffffff:
            raise ValueError('no PWM phandle')
        put(PWM, 'phandle', ph)
        put(PWM, 'compatible', 'xiaomi,cezanne-pwm')
        put(PWM, '#pwm-cells', 3)
        if ir:
            check(IR, 'compatible', 'mediatek,irtx-pwm')
            if 'pinctrl-names' in sp.check_output(['fdtget', '-p', dt, IR], text=True).split():
                check(IR, 'pwm_ch', [0])
                check(IR, 'pinctrl-names', 'irtx_gpio_led_default irtx_gpio_led_set')
            else:
                # Vendor fragment 11 supplies channel 0 and its pinctrl states.
                check(IR, 'pwm_ch', [3])
            check(IR, 'pwm_data_invert', [0])
            put(IR, 'pwms', ph, 0, 26310, 0)
            put(IR, 'compatible', 'xiaomi,cezanne-irtx')
        if motor:
            check(MOTOR, 'compatible', 'ti,drv8846')
            put(MOTOR, 'pwms', ph, 2, 54171, 0)
    if nfc:
        check(I2C, 'compatible', 'mediatek,i2c')
        check(I2C, 'reg', [0, 0x11f01000, 0, 0x1000, 0, 0x11000580, 0, 0x80])
        check(I2C, 'id', [6])
        check(I2C, 'clocks', [int(get('/imp_iic_wrap_n@11f02000', 'phandle'), 16),
                              2, int(get('/infracfg_ao@10001000', 'phandle'), 16), 112])
        if exists(NFC):
            check(I2C, 'clock-frequency', [400000])
            check(NFC, 'compatible', 'qcom,nq-nci')
            check(NFC, 'reg', [0x28])
            check(NFC, 'interrupts', [11, 4, 11, 0])
            provider = int(get('/pinctrl', 'phandle'), 16)
            for name, num in [('irq', 11), ('ven', 18), ('firm', 10), ('clkreq', 17)]:
                check(NFC, 'qcom,nq-' + name, [provider, num, 0])
            clk = '/pinctrl/nfc_clk_req_active'
            check(clk + '/pins_cmd_dat', 'pinmux', [0x1101])
            put(NFC, 'pinctrl-0', int(get(clk, 'phandle'), 16))
        else:
            # Stock fragments 16 and 44 supply the NCI client and bus speed.
            # Fragment 17 supplies a phandle for the otherwise empty default
            # state. Merge only CLKREQ, avoiding nfc_active which raises VEN.
            check('/__symbols__', 'i2c6', I2C)
            check('/__symbols__', 'pio', '/pinctrl')
            if exists('/pinctrl/nfc_default'):
                raise ValueError('unexpected NFC pinctrl state')
            pin = '/pinctrl/nfc_default/pins_cmd_dat'
            sp.check_call(['fdtput', '-cp', dt, pin])
            put(pin, 'pinmux', 0x1101)
            put(pin, 'slew-rate', 0)
            put(pin, 'drive-strength', 2)
            for key in ['input-enable', 'bias-pull-up']:
                sp.check_call(['fdtput', dt, pin, key])
        put('/aliases', 'i2c6', I2C)
        put(I2C, 'ch-offset-i2c', 0)
        put(I2C, 'compatible', 'mediatek,mt6873-i2c')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('src', type=Path)
    p.add_argument('dest', type=Path)
    for opt in ['ir', 'motor', 'nfc', 'fsa']:
        p.add_argument('--' + opt, action='store_true')
    args = p.parse_args()
    if not (args.ir or args.motor or args.nfc or args.fsa):
        p.error('select --ir, --motor, --nfc or --fsa')
    with tempfile.TemporaryDirectory() as tmp:
        dt = Path(tmp) / 'test.dtb'
        dt.write_bytes(args.src.read_bytes())
        patch(dt, ir=args.ir, motor=args.motor, nfc=args.nfc, fsa=args.fsa)
        with args.dest.open('xb') as out:
            out.write(dt.read_bytes())


if __name__ == '__main__':
    main()
