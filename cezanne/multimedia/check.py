#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check JPEG register offsets and the J10 DMA topology, using offline DTs only."""
from pathlib import Path
import re
import subprocess
import sys


def get(dt, node, key, strings=False):
    raw = subprocess.check_output(
        ['fdtget', '-t', 's' if strings else 'x', dt, node, key], text=True
    ).split()
    return raw if strings else [int(v, 16) for v in raw]


def expect(dt, node, key, expected):
    actual = get(dt, node, key, isinstance(expected[0], str))
    if actual != expected:
        raise ValueError(f'{node} {key}: {actual} != {expected}')


def registers(stock, staged):
    def read(path, prefix):
        pattern = rf'^#define\s+{prefix}(\w+)\s+(0x\w+)\s*$'
        return {k: int(v, 16) for k, v in re.findall(pattern, path.read_text(), re.M)}

    reg = read(stock / 'mtk_jpeg_enc_reg.h', 'JPGENC_')
    new = read(staged / 'mtk_jpeg_enc_hw.h', 'JPEG_ENC_')
    if len(reg) != 23 or not reg.items() <= new.items():
        raise ValueError(f'MT6885 register mismatch {reg.items() - new.items()}')
    print('JPEG: all 23 stock encoder MMIO offsets match')


def audit(stock, merged):
    if get(merged, '/', 'compatible', True)[:2] != ['xiaomi,cezanne', 'mediatek,mt6885']:
        raise ValueError('requires Cezanne')
    m4u = ['/m4u@1411a000', '/m4u@1f027000']
    for core, addr in enumerate((0x17030000, 0x17830000)):
        node = f'/jpgenc@{addr:x}'
        larb = f'/smi_larb{core + 7}@{addr - 0x20000:x}'
        gate = ['/venc_gcon@17000000', '/venc_c1_gcon@17800000'][core]
        ports = [(core + 7) * 32 + p for p in range(7, 11)]
        for dt in (stock, merged):
            expect(dt, node, 'reg', [0, addr, 0, 0x10000])
            expect(dt, node, 'compatible', ['mediatek,jpgenc'])
            expect(dt, node, 'port-id', ports)
            expect(dt, node, 'interrupts', [0, 0x135 + 5 * core, 4])
            expect(dt, node, 'clock-names', ['jpgenc'])
            expect(dt, node, 'clocks', get(dt, gate, 'phandle') + [3])
            expect(dt, node, 'mediatek,larb', get(dt, larb, 'phandle'))
            expect(dt, larb, 'mediatek,larb-id', [7 + core])
        owner, = [m for m in m4u if get(stock, larb, 'phandle')[0] in
                  get(stock, m, 'mediatek,larbs')]
        expect(merged, owner, '#iommu-cells', [1])
        route = [v for p in ports for v in (get(merged, owner, 'phandle')[0], p)]
        blockers = []
        if get(merged, node, 'iommus') != route:
            blockers.append('incomplete or mismatched iommus')
        if get(merged, larb, 'phandle')[0] not in get(merged, owner, 'mediatek,larbs'):
            blockers.append('larb absent from M4U')
        props = subprocess.check_output(['fdtget', '-p', merged, node], text=True).split()
        if 'power-domains' not in props:
            blockers.append('no power-domains')
        print(f'{node}: stock LARB{core + 7} belongs to {owner}, ports',
              *[hex(p) for p in ports], 'DT blockers:', ', '.join(blockers) or 'none')
    # The hybrid decoder is not wired like the V4L2 encoder.
    if len(get(merged, '/jpgdec@17040000', 'reg')) < 12:
        raise ValueError('unexpected hybrid decoder topology')


if __name__ == '__main__':
    stock, staged, live, merged = map(Path, sys.argv[1:])
    registers(stock, staged)
    audit(live, merged)
