#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Generate J10 C-PHY tables from the 4.14 IMX682 burst-mode branch."""
from pathlib import Path
import re
import sys


def before(text, marker):
    if text.count(marker) != 1:
        raise ValueError(marker)
    return text.split(marker)[0]


def prepare(source, out):
    src = source.read_text()
    for anchor in ('#define USE_BURST_MODE 1', '#define DPHY_2LANE 0',
                   '#define LRCSize 252', '.mirror = IMAGE_NORMAL,'):
        before(src, anchor)
    lines = ['/* SPDX-License-Identifier: GPL-2.0-only */']
    for name, length in (('init', 639), ('preview', 74)):
        body = re.search(rf'static kal_uint16 imx682sunny_{name}_setting\[\]\s*=\s*\{{(.*?)\}};', src, re.S)[1]
        body = re.sub(r'/\*.*?\*/|//[^\n]*', '', body, flags=re.S)
        before(body, '#if DPHY_2LANE')
        active = before(body, '#endif').split('#else')
        if len(active) != 2:
            raise ValueError('missing C-PHY branch')
        data = [int(x.strip(), 0) for x in active[1].split(',') if x.strip()]
        if len(data) != 2 * length:
            raise ValueError('unexpected table length')
        pairs = list(zip(data[::2], data[1::2]))
        regs = dict(pairs)
        if name == 'init':
            expected = {0x0136: 24, 0x0137: 0, 0x0111: 3}
        else:
            expected = {0x0112: 10, 0x0113: 10, 0x0114: 2}
            for addr, x in ((0x034c, 4624), (0x034e, 3472), (0x0342, 9432),
                            (0x0340, 3636), (0x0202, 3588)):
                expected.update({addr: x >> 8, addr+1: x & 255})
        if not expected.items() <= regs.items():
            raise ValueError(f'bad timing {expected.items()-regs.items()}')
        lines.append(f'static const struct reg8 {name}_table[] = {{')
        for r, v in pairs:
            if not (0x0111 <= r <= 0xffff and 0 <= v <= 255):
                raise ValueError(f'{name} stream/reset/invalid entry {r:x} {v:x}')
            lines.append(f'\t{{ 0x{r:04x}, 0x{v:02x} }},')
        lines.append('};')
    (out / 'tables.h').write_text('\n'.join(lines)+'\n')
    # Reuse board wiring and voltage checks. Exclude the one-shot ID probe and its registration.
    base = Path(__file__).resolve().parents[1]
    glue = before((base / 'j10-imx682.c').read_text(), 'static int __init j10_probe(')
    glue = glue[glue.index('#include <linux/clk.h>'):]
    (out / 'board.h').write_text('/* SPDX-License-Identifier: GPL-2.0-only */\n'+glue)
    power = before((base / 'imx682-id.h').read_text(), 'static int j10_power_cycle(')
    (out / 'imx682-id.h').write_text(power+'\n#endif\n')
    print('IMX682 Sunny 639 global + 74 preview writes, 3-trio C-PHY RAW10 4624x3472 30fps')


if __name__ == '__main__':
    prepare(*map(Path, sys.argv[1:]))
