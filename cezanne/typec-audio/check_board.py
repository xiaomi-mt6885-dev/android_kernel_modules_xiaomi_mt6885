#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check passive switch wiring, move FSA before TCPM on a copy only."""
from pathlib import Path
import subprocess
import sys

dt, before, after = map(Path, sys.argv[1:])
if before.resolve() == after.resolve():
    raise SystemExit('refusing to overwrite baseline')

def get(dev, key, fmt='s'):
    return subprocess.check_output(['fdtget', '-t', fmt, dt, dev, key], text=True).strip()

def check(ok, reason):
    if not ok:
        raise SystemExit(reason)

switch = '/i2c9@11CB1000/fsa4480@42'
sink = '/i2c5@11F00000/usb_type_c@4e/connector'
acc = '/accdet'
check(get(switch, 'compatible') == 'mediatek,fsa4480-audioswitch', 'bad mux')
check(get(switch, 'reg', 'x') == '42', 'bad address')
check(get(switch, 'pinctrl-names') == 'uart_enable uart_disable', 'bad pinctrl')
check(get(acc, 'compatible') == 'mediatek,pmic-accdet', 'bad accdet')
check(get(acc, 'fsa4480-i2c-handle', 'x') == get(switch, 'phandle', 'x'), 'bad FSA link')
check(all(get(n, 'status') in ('ok', 'okay') for n in (switch, acc)), 'disabled')
check('mode-switch' not in subprocess.check_output(['fdtget', '-p', dt, sink], text=True).split(),
      'another mux is present')
check(not subprocess.check_output(['fdtget', '-l', dt, sink], text=True).strip(),
      'connector already has children, inspect its graph')
lines = before.read_text().splitlines()
for name in ('i2c-mt65xx', 'j10-fsa4480', 'j10-tcpm'):
    check(lines.count(name) == 1, f'expected one {name}')
lines.remove('j10-fsa4480')
lines.insert(lines.index('j10-tcpm'), 'j10-fsa4480')
check(lines.index('i2c-mt65xx') < lines.index('j10-fsa4480'), 'I2C is too late')
after.write_text('\n'.join(lines) + '\n')
print('PASS Cezanne FSA, ACCDET, no static switch dependency and candidate load order')
