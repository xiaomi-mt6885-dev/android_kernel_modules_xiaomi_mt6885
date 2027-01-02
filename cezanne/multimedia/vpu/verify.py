#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Extract the stock LK layout. Do not fabricate LK properties on the staged DT."""
from pathlib import Path
import struct
import subprocess
import sys

stock, merged, output = map(Path, sys.argv[1:])


def get(dt, node, prop):
    return [int(x, 16) for x in subprocess.check_output(
        ['fdtget', '-t', 'x', dt, node, prop], text=True).split()]


nodes = [f'/vpu_core{i}@1903{i}000' for i in range(3)]
for i, node in enumerate(nodes):
    for prop in ('reg', 'interrupts', 'id', 'reset-vector', 'main-prog',
                 'kernel-lib', 'work-buf', 'iommus'):
        if get(stock, node, prop) != get(merged, node, prop):
            raise ValueError(f'{node}: {prop} changed')
    if get(merged, node, 'id') != [i]:
        raise ValueError(f'{node}: bad core ID')
regions = subprocess.check_output(['fdtget', '-l', stock, '/reserved-memory'], text=True)
region, = ['/reserved-memory/' + n for n in regions.split() if n.endswith('-vpu_binary')]
reg = get(stock, region, 'reg')
core = nodes[0]
if reg != [0, *get(stock, core, 'bin-phy-addr'), 0, *get(stock, core, 'bin-size')]:
    raise ValueError('LK region mismatch')
get(stock, region, 'no-map')
values = []
for key in ('bin-size', 'img-head', 'pre-bin', 'algo'):
    values += get(stock, core, key)
for node in nodes:
    values += get(stock, node, 'iram-data')
output.write_bytes(struct.pack('<15I', *values))
print('VPU DT core windows, routing, LK reservation and no-map passed')
