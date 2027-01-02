#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Wire J10 ACCDET providers to the single FSA input on a bench DTB copy."""
import subprocess as sp
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

FSA = '/i2c9@11CB1000/fsa4480@42'
ACC = '/accdet'
PW = '/pwrap@10026000'
PMIC = PW + '/mt6359-pmic'
ADC = PMIC + '/mt635x-auxadc'
EFUSE = PMIC + '/efuse'


def check(value, reason):
    if not value:
        raise SystemExit(reason)


def get(dt, path, key, fmt='s'):
    return sp.check_output(['fdtget', '-t', fmt, dt, path, key], text=True).strip()


def props(dt, path):
    return sp.check_output(['fdtget', '-p', dt, path], text=True).split()


def tree(dt):
    return sp.check_output(['dtc', '-q', '-q', '-q', '-I', 'dtb', '-O', 'dts', '-s', dt])


def build(dt, dst):
    check(dt.resolve() != dst.resolve(), 'refusing in-place update')
    check('xiaomi,cezanne' in get(dt, '/', 'compatible').split(), 'wrong board')
    for node, compat in ((FSA, 'mediatek,fsa4480-audioswitch'), (ACC, 'mediatek,pmic-accdet'),
                         (PW, 'mediatek,mt6885-pwrap'), (PMIC, 'mediatek,mt6359-pmic'),
                         (ADC, 'mediatek,mt6359p-auxadc'), (EFUSE, 'mediatek,mt6359p-efuse')):
        check(get(dt, node, 'compatible') == compat, f'wrong compatible at {node}')
        if 'status' in props(dt, node):
            check(get(dt, node, 'status') in ('ok', 'okay'), f'disabled {node}')

    def handle(node):
        value = get(dt, node, 'phandle', 'u')
        check(0 < int(value) < 0xffffffff, f'invalid phandle at {node}')
        return value

    check(get(dt, FSA, 'reg', 'x') == '42', 'wrong FSA address')
    check(get(dt, ACC, 'fsa4480-i2c-handle', 'u') == handle(FSA), 'broken FSA link')
    for key, value in (('accdet-mic-mode', '2'), ('accdet-mic-vol', '5'),
                       ('headset-three-key-threshold', '0 80 220 400')):
        check(get(dt, ACC, key, 'u') == value, f'unexpected {key}')
    check(get(dt, ADC, '#io-channel-cells', 'u') == '1', 'invalid PMIC provider')
    check(get(dt, ADC + '/accdet', 'channel', 'u') == '9', 'wrong PMIC channel')
    check(set(props(dt, ADC + '/accdet')) == {'channel'}, 'unexpected ADC scaling/status')
    wiring = {
        'xiaomi,accdet-pwrap': ('u', handle(PW)),
        'io-channels': ('u', handle(ADC) + ' 9'),
        'io-channel-names': ('s', 'accdet'),
        'nvmem': ('u', handle(EFUSE)),
        'nvmem-names': ('s', 'pmic-accdet'),
    }
    check(len({handle(n) for n in (PW, PMIC, FSA, ADC, EFUSE)}) == 5, 'phandle collision')
    check(not set(wiring).intersection(props(dt, FSA)), 'existing FSA consumer properties')
    with TemporaryDirectory(dir=dst.parent) as tmp:
        candidate = Path(tmp) / 'candidate.dtb'
        candidate.write_bytes(dt.read_bytes())
        for prop, (fmt, value) in wiring.items():
            sp.check_call(['fdtput', '-t', fmt, candidate, FSA, prop, *value.split()])
            check(get(candidate, FSA, prop, fmt) == value, f'readback of {prop}')
        copy = Path(tmp) / 'removed.dtb'
        copy.write_bytes(candidate.read_bytes())
        for prop in wiring:
            sp.check_call(['fdtput', '-d', copy, FSA, prop])
        check(tree(copy) == tree(dt), 'other DT content changed')
        candidate.replace(dst)
    print('PASS J10 ACCDET, PMIC channel 9, efuse, only five properties added to FSA')


if __name__ == '__main__':
    build(*map(Path, sys.argv[1:]))
