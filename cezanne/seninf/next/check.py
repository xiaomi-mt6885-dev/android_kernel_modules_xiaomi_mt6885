#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the actual J10 DT, board HAL clock IDs, and 4.14 clock gate table."""
from pathlib import Path
import re
import subprocess as sp
import sys

dt, lib, stock = map(Path, sys.argv[1:])


def get(node, prop, fmt='s'):
    return sp.check_output(['fdtget', '-t', fmt, dt, node, prop], text=True).strip()


def require(cond, reason):
    if not cond:
        raise SystemExit(reason)


require('xiaomi,cezanne' in get('/', 'compatible').split(), 'wrong board')
for n in range(8):
    base = 0x1a004000 + n * 4096
    path = f'/seninf{n+1}@{base:x}'
    require(get(path, 'reg', 'x') == f'0 {base:x} 0 1000', path)
    require(get(path, 'compatible') == f'mediatek,seninf{n+1}', path)
    status = sp.check_output(['fdtget', '-d', 'okay', dt, path, 'status'], text=True).strip()
    require(status in ('okay', 'ok'), f'disabled {path}')
require(get('/cam_smi_subcom@1a00c000', 'reg', 'x') == '0 1a00c000 0 1000', 'SMI boundary')
require(get('/topckgen@10000000', 'reg', 'x') == '0 10000000 0 1000', 'TOPCKGEN boundary')

dump = sp.check_output(['aarch64-linux-gnu-objdump', '-dC', '--start-address=0x5140c',
                        '--stop-address=0x51628', lib], text=True)
require('SeninfDrvImp::dumpClk()' in dump and dump.count('<ioctl@plt>') == 8, 'HAL dumpClk')
require(dump.count('#0x7355') == 8 and dump.count('#0xc004') == 8, 'HAL ioctl')
ids = [int(k, 16) for k in re.findall(r'\bmov\s+w[89], #0x([a-f0-9]+)', dump)]
require(ids == [11, 43, 23, 24, 25, 26, 62, 63], 'HAL CKGEN IDs')
src = (stock/'drivers/clk/mediatek/clk-fmeter-mt6885.c').read_text()
table = src.split('static unsigned int mux_table[64][2] = {', 1)[1].split('};', 1)[0]
gates = [(int(reg, 0), int(bit)) for reg, bit in re.findall(r'\{(0x[\dA-Fa-f]+|0), (\d+)\}', table)]
require(len(gates) == 64, 'stock gate table')
local = Path('rx.h').read_text().split('rx_clocks[] = {', 1)[1].split('};', 1)[0]
entries = [(int(idx), int(reg, 0), int(bit)) for idx, reg, bit in
           re.findall(r'\{ (\d+), (0x[0-9a-f]+), (\d+) \}', local)]
require(entries == [(idx, *gates[idx]) for idx in ids], '4.14 gate mismatch')
print('PASS test105 DT 8 x 4 KiB before SMI, stock dumpClk IDs and MT6885 CKGEN gates')
