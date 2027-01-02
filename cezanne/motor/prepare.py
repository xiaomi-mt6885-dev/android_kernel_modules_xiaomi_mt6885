#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Prepare an offline J10 motor tree after peripherals/patch_dt.py --motor."""
from pathlib import Path
from subprocess import check_output, check_call
from tempfile import TemporaryDirectory
import sys

NODE = '/drv8846@0'
PINS = '/pinctrl/motor_gpio_default'
PWM = '/pwm@11006000'
LINES = [('mode0', 188), ('mode1', 184), ('sleep', 186), ('dir', 185), ('pwren', 128)]


def prepare(dt):
    def raw(node, name, typ='x'):
        return check_output(['fdtget', '-t', typ, dt, node, name], text=True).strip()

    def match(node, name, expected):
        if isinstance(expected, str):
            value = raw(node, name, 's')
        else:
            value = [int(a, 16) for a in raw(node, name).split()]
        if value != expected:
            raise ValueError(f'{node} {name} {value!r} != {expected!r}')

    if raw('/', 'compatible', 's').split()[:2] != ['xiaomi,cezanne', 'mediatek,mt6885']:
        raise ValueError('requires Cezanne')
    match(PWM, 'compatible', 'xiaomi,cezanne-pwm')
    match(PWM, '#pwm-cells', [3])
    match(NODE, 'pwms', [int(raw(PWM, 'phandle'), 16), 2, 54171, 0])
    match(NODE, 'compatible', 'ti,drv8846')
    match(NODE, 'motor,step-mode', [2])
    match(NODE, 'pinctrl-0', [int(raw(PINS, 'phandle'), 16)])
    match(NODE, 'pinctrl-names', 'default')
    match(PINS + '/pins_cmd6_dat', 'pinmux', [0x9802])
    if check_output(['fdtget', '-p', dt, PINS + '/pins_cmd6_dat'],
                    text=True).split() != ['pinmux']:
        raise ValueError('unexpected STEP pin settings')
    expected = {'pins_cmd%d_dat' % i for i in range(1, 7)}
    if set(check_output(['fdtget', '-l', dt, PINS], text=True).split()) != expected:
        raise ValueError('unexpected motor pinctrl layout')
    gpio = int(raw('/pinctrl', 'phandle'), 16)
    for i, (name, num) in enumerate(LINES, 1):
        sub = f'{PINS}/pins_cmd{i}_dat'
        match(sub, 'pinmux', [num << 8])
        match(NODE, 'motor,gpio-' + name, [gpio, num, 0])
        # Stock default sets sleep and power high before probe. Keep only
        # the STEP pinmux. Descriptor requests take all five control pins.
        check_call(['fdtput', '-r', dt, sub])
        check_call(['fdtput', '-t', 'u', dt, NODE, name + '-gpios', str(gpio), str(num), '0'])
        match(NODE, name + '-gpios', [gpio, num, 0])
    if check_output(['fdtget', '-l', dt, PINS], text=True).split() != ['pins_cmd6_dat']:
        raise ValueError('unsafe motor pin state')
    check_call(['fdtput', '-t', 's', dt, NODE, 'compatible', 'xiaomi,cezanne-drv8846'])
    match(NODE, 'compatible', 'xiaomi,cezanne-drv8846')


if __name__ == '__main__':
    source, dest = map(Path, sys.argv[1:])
    with TemporaryDirectory() as tmp:
        dt = Path(tmp) / 'test.dtb'
        dt.write_bytes(source.read_bytes())
        prepare(dt)
        with dest.open('xb') as out:
            out.write(dt.read_bytes())
