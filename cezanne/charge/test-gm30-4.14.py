#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Test the J10 GM30 patch on a private copy of two 4.14 driver files."""
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
BAT = Path('drivers/power/supply/mediatek/battery_cezanne')


def check(ok, message):
    if not ok:
        raise ValueError(message)


def part(text, start, end):
    check(text.count(start) == 1, f'missing or duplicate {start}')
    return start + text.split(start, 1)[1].split(end, 1)[0]


def test(src, tmp):
    d = tmp / BAT
    d.mkdir(parents=True)
    for name in ['mtk_battery.c', 'mtk_battery_core.c']:
        shutil.copyfile(src / BAT / name, d / name)
    sp.run(['git', 'apply', '--whitespace=error-all',
            HERE / 'j10-gm30-4.14.patch'], cwd=tmp, check=True)
    driver = (d / 'mtk_battery.c').read_text()
    core = (d / 'mtk_battery_core.c').read_text()
    for stale in ['cezanne_battery_get_cycles', 'sync_cycle_count',
                  'POWER_SUPPLY_PROP_MAXIM_BATT_CYCLE_COUNT']:
        check(stale not in driver + core, f'remaining pack counter path: {stale}')

    startup = part(driver, 'static int __init battery_init(void)', '\n}')
    init = 'WRITE_ONCE(gm.bat_cycle, -ENODATA);'
    check(startup.index(init) < startup.index('netlink_kernel_create(')
          < startup.index('platform_driver_register('), 'initialization order')
    check((driver + core).count('gm.bat_cycle,') == 2, 'unexpected cycle write')
    helper = part(driver, 'static int gm30_get_cycles(', '\n}') + '\n}\n'
    (tmp / 'init.inc').write_text(init + '\n')
    (tmp / 'get.inc').write_text(helper)
    daemon = part(core, 'void fg_daemon_comm_INT_data(', '\n}')
    request = part(daemon, 'case FG_SET_BAT_CYCLES:', 'case FG_SET_OCV_mah:')
    check('case FG_SET_NCAR:' in request, 'missing separate NCAR command')
    (tmp / 'set.inc').write_text(request)
    for name in ['bms_get_property', 'bms_get_property_maxim', 'battery_get_property']:
        getter = part(driver, 'static int ' + name + '(', '\n}')
        case = part(getter, 'case POWER_SUPPLY_PROP_CYCLE_COUNT:', 'case POWER_SUPPLY_PROP_CAPACITY:')
        check('return gm30_get_cycles(val);' in case, f'{name} ignores GM30')
        (tmp / 'case.inc').write_text(case)
        exe = tmp / 'test'
        sp.run([os.environ.get('CC', 'cc'), '-std=gnu11', '-O2', '-Wall', '-Werror',
                '-fsanitize=undefined', '-fno-sanitize-recover=all', '-I', tmp,
                HERE / 'test-gm30-4.14.c', '-o', exe], cwd=tmp, check=True)
        sp.run([exe], cwd=tmp, check=True)
        print(f'PASS {name} GM30 unavailable, zero, update, negative, NCAR and full range')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(f'usage: {sys.argv[0]} /path/to/unpatched/4.14')
    with TemporaryDirectory() as work:
        test(Path(sys.argv[1]), Path(work))
