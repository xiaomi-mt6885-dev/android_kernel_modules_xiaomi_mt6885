#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check dynamic reservation, both DSP endpoints and SCP VOW mailbox in a merged J10 DTB."""
import subprocess
import sys


def get(node, key, fmt='x'):
    raw = subprocess.check_output(['fdtget', '-t', fmt, sys.argv[1], node, key], text=True)
    return raw.split() if fmt == 's' else [int(v, 16) for v in raw.split()]


if 'xiaomi,cezanne' not in get('/', 'compatible', 's'):
    raise ValueError('wrong board')
share = '/reserved-memory/reserve-memory-adsp_share'
common = '/adsp_common@10800000'
scp = '/scp@10700000'
pool = get(share, 'size')
if len(pool) != 2 or pool[0]:
    raise ValueError('bad ADSP pool address cells')
if not (get(share, 'alignment') == [0, 0x10000]):
    raise ValueError('unexpected ADSP region or mailbox')
if not (get(share, 'alloc-ranges') == [0, 0x40000000, 0, 0x40000000]):
    raise ValueError('unexpected ADSP region or mailbox')
if not (get(share, 'no-map') == []):
    raise ValueError('unexpected ADSP region or mailbox')
sizes = []
for key in ['ipidma-a', 'ipidma-b', 'logger-a', 'logger-b', 'c2c',
            'dbg-dump-a', 'dbg-dump-b', 'core-dump-a', 'core-dump-b', 'audio']:
    sizes.extend(get(common, 'adsp-rsv-' + key))
if not (sizes[:-1] == [0x100000] * 2 + [0x80000] * 2 + [0x40000] + [0x80000] * 2 + [1024] * 2):
    raise ValueError('unexpected ADSP region or mailbox')
if (pool[1], sizes[-1]) not in ((0x1000000, 0x5c0000), (0x9c0000, 0x575000)):
    raise ValueError('invalid reserve-memory-adsp_share / adsp-rsv-audio pair')
if sum(sizes) != 0x440800 + sizes[-1] or sum(sizes) > pool[1]:
    raise ValueError('ADSP layout overflow')
for i, address in enumerate([0x10820000, 0x10850000]):
    node = f'/adsp_core{i}@{address:x}'
    ph = get(common, 'phandle')[0]
    if not (get(node, 'system') == [0, 0x56000000 + i * 0x700000, 0, 0x700000]):
        raise ValueError('unexpected ADSP region or mailbox')
    if not (get(node, 'mboxes') == [ph, 2 * i, ph, 2 * i + 1]):
        raise ValueError('unexpected ADSP region or mailbox')
for node, first, count in [(common, 0x10806000, 4), (scp, 0x107fb000, 1)]:
    regs = get(node, 'reg')
    names = get(node, 'reg-names', 's')
    offsets = {'base': 0, 'set': 0x100, 'clr': 0x10c}
    if node == common:
        offsets.update(send=0x104, recv=0x108)
    for i in range(count):
        for name, offset in offsets.items():
            start = names.index(f'mbox{i}_{name}') * 4
            expected = [0, first + i * 0x1000 + offset, 0, 256 if name == 'base' else 4]
            if not (regs[start:start + 4] == expected):
                raise ValueError('unexpected ADSP region or mailbox')
print('DT passed for 10 shared regions, 2 ADSP cores, 4 ADSP mailboxes and VOW mailbox 0')
