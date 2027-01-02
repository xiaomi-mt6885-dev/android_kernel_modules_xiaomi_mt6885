#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Extract MT6885 gate ID, bit, polarity, hold and SPM data from the 4.14 tree."""
from pathlib import Path
import ctypes
import re
from shutil import copyfile
from subprocess import check_call, check_output
import sys

# DT node, clock table, power island, mux, valid IDs and register bits.
BANKS = (
    ('camsys@1a000000', 'camsys_main', 'CAM', 'CAM', (0, None, 1, 6, 7, 2, 3, *range(8, 18))),
    *[(f'camsys_raw{x}@1a0{4+i*2}f000', f'camsys_raw{x}', 'CAM_RAW'+x.upper(),
       'CAM', (0, 1, 2)) for i, x in enumerate('abc')],
    ('imgsys_config@15020000', 'imgsys1', 'ISP', 'IMG1', (0, 1, 2, 6, 7, 8)),
    ('imgsys2_config@15820000', 'imgsys2', 'ISP2', 'IMG2', (0, 1, 2, 6, 7, 8)),
    ('ipesys_config@1b000000', 'ipesys', 'IPE', 'IPE', tuple(range(7))),
    ('vdec_soc_gcon@1600f000', 'vdec_soc_gcon', 'VDE', 'VDEC', (0, 0, 4, 8, 0, 4, 8)),
    ('vdec_gcon@1602f000', 'vdec_gcon', 'VDE2', 'VDEC', (0, 0, 4, 8, 0, 4, 8)),
    ('venc_gcon@17000000', 'venc_gcon', 'VEN', 'VENC', (0, 4, 8, 12, 16, 28)),
    ('venc_c1_gcon@17800000', 'venc_c1_gcon', 'VEN_CORE1', 'VENC', (0, 4, 8, 12, 16, 28)),
)


def get(dt, node, key, strings=False):
    raw = check_output(['fdtget', '-t', 's' if strings else 'x', dt, '/'+node, key], text=True)
    return raw.split() if strings else [int(v, 16) for v in raw.split()]


def prepare(stock, live, dt, out):
    clk = stock / 'drivers/clk/mediatek'
    gates = (clk / 'clk-mt6885.c').read_text()
    pg = (clk / 'clk-mt6885-pg.c').read_text()
    ids = (stock / 'include/dt-bindings/clock/mt6885-clk.h').read_text()
    ids = {k: int(v) for k, v in re.findall(r'^#define\s+(\w+)\s+(\d+)\s*$', ids, re.M)}
    regs = {k: tuple(int(v, 16) for v in re.findall(r'_ofs\s*=\s*(0x[\da-fA-F]+)', body))
            for k, body in re.findall(r'struct mtk_gate_regs (\w+) = \{(.*?)\};', gates, re.S)}
    result = ['/* SPDX-License-Identifier: GPL-2.0-only */', 'static const struct bank banks[] = {']
    top = 'topckgen@10000000'
    parent, = get(dt, top, 'phandle')
    target = out / 'bench-only.dtb'
    copyfile(dt, target)
    total = 0
    routes = {}
    for node, table, island, mux, bits in BANKS:
        comp = get(dt, node, 'compatible', True)
        reg = get(dt, node, 'reg')
        base = int(node.split('@')[1], 16)
        phandle, = get(dt, node, 'phandle')
        if (len(comp) != 2 or comp[1] != 'syscon' or comp != get(live, node, 'compatible', True)
                or reg != get(live, node, 'reg') or reg[:3] != [0, base, 0]
                or get(dt, node, '#clock-cells') != [1]):
            raise ValueError(f'invalid DT clock resource {node}')
        pwr = int(re.search(rf'#define {island}_PWR_STA_MASK\s+\(0x1 << (\d+)\)', pg)[1])
        con = int(re.search(rf'#define {island}_PWR_CON\s+SPM_REG\((0x\w+)\)', pg)[1], 16)
        if con != 0x300 + 4*pwr:
            raise ValueError(f'bad SPM control register {node}')
        parent_id = ids['TOP_MUX_'+mux]
        raw = re.search(rf'struct mtk_gate {table}_clks\[\].*?= \{{(.*?)\}};', gates, re.S)[1]
        entries = re.findall(r'GATE([_A-Z]*)\(\s*(\w+),\s*"(\w+)",\s*"(\w+)",'
                             r'\s*(\w+),\s*(\d+),\s*(\d+)\)', raw)
        found = {}
        result.append(f'\t{{ "{comp[0]}", {base:#x}, {reg[3]:#x}, {pwr}, {parent_id}, {{')
        for kind, key, name, par, regname, shift, inv in entries:
            i = ids[key]
            inv, shift = int(inv), int(shift)
            set_, clear, status = regs[regname]
            offsets = (4, 8, 0)
            if mux == 'VDEC':
                offset = 8 if i == 1 else 0x200 if i <= 4 else 0
                offsets = offset, offset + 4, offset
            if (i in found or par != mux.lower()+'_sel' or shift != bits[i-1]
                    or inv != ('INV' in kind) or inv != mux.startswith('V')
                    or offsets != (set_, clear, status) or clear + 4 > reg[3]):
                raise ValueError(f'bad gate {key}')
            hold = int('DUMMY' in kind)
            found[i] = shift
            result.append(f'\t\t[{i}] = {{ "{name}", {set_}, {clear}, {status}, {shift}, {inv}, {hold} }},')
        if found != {idx: b for idx, b in enumerate(bits, 1) if b is not None}:
            raise ValueError(f'incomplete gates {table} {found}')
        total += len(found)
        routes[phandle] = found
        result.append('\t} },')
        check_call(['fdtput', '-t', 's', target, '/'+node, 'compatible', 'xiaomi,j10-media-gates', *comp])
        check_call(['fdtput', '-t', 'u', target, '/'+node, 'xiaomi,top-mux', str(parent), str(parent_id)])
    # The 4.14 header has a dead CAMSYS_MAIN_LARBX slot at ID 2.
    # Validate the actual consumer phandles instead of synthesizing that clock.
    lib = ctypes.CDLL('libfdt.so.1')
    lib.fdt_getprop.restype = ctypes.c_void_p
    blob = dt.read_bytes()
    count = 0
    for node in ('camsys@1a000000', 'seninf_top@1a004000', 'imgsys_config@15020000',
                 'jpgenc@17030000', 'jpgenc@17830000', 'venc@17000000', 'vdec@16000000'):
        clocks = get(dt, node, 'clocks')
        while clocks:
            provider = clocks.pop(0)
            off = lib.fdt_node_offset_by_phandle(blob, provider)
            size = ctypes.c_int()
            addr = lib.fdt_getprop(blob, off, b'#clock-cells', ctypes.byref(size))
            if not addr or size.value != 4:
                raise ValueError(f'bad clock phandle {node} {provider:x}')
            cells = int.from_bytes(ctypes.string_at(addr, 4), 'big')
            if cells > len(clocks):
                raise ValueError(f'truncated clock specifier {node}')
            if not cells:
                continue
            index = clocks[0]
            clocks = clocks[cells:]
            if provider in routes:
                if index not in routes[provider]:
                    raise ValueError(f'{node} requests unsupported provider {provider:x} id {index}')
                count += 1
    result.append('};')
    (out / 'banks.h').write_text('\n'.join(result)+'\n')
    print(f'4.14 CCF {total} gates, {len(BANKS)} banks, {count} consumer links verified')


if __name__ == '__main__':
    prepare(*map(Path, sys.argv[1:]))
