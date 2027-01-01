#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
r"""Run the J10 cycle-count regression on the host with CC=gcc or CC=clang.

From modules/ run python3 cezanne/charge/test-cycle.py for the source check.
To include the merged board and the packed J10 v4 PLATFORM ramdisk, run

    p=../out/j10-069/combo089
    CC=clang python3 cezanne/charge/test-cycle.py --dtb "$p/merged.dtb" \
        --vendor-boot "$p/v4-current/vendor_boot.img"

The optional image checks need fdtget. They do not access a device.
"""

import argparse
import gzip
import os
from pathlib import Path
import re
import struct
import subprocess as sp
import sys
from tempfile import TemporaryDirectory
import zlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SUPPLY = ROOT / 'kernel_device_modules-6.12/drivers/power/supply'
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / 'cannon'))
from pack_boot import read_cpio


def require(ok, why):
    if not ok:
        raise ValueError(why)


def check_source(tmp):
    source = (SUPPLY / 'mtk-battery-manager.c').read_text()
    prop = 'POWER_SUPPLY_PROP_CYCLE_COUNT'
    props = source.split('battery_props[] = {', 1)[1].split('};', 1)[0]
    require(props.count(prop) == 1, 'battery must expose one cycle property')
    gauge = (SUPPLY / 'mt6359p-gauge.c').read_text()
    gauge_props = gauge.split('gauge_properties[] = {', 1)[1].split('};', 1)[0]
    require(prop not in gauge_props, 'mtk-gauge exposes a second cycle property')
    getter = source.split('static int bs_psy_get_property(', 1)[1].split('\n}', 1)[0]
    cases = re.findall(r'^\s*case ' + prop + r':.*?(?=^\s*(?:case |default:))',
                       getter, re.M | re.S)
    require(len(cases) == 1 and cases[0].rstrip().endswith('break;'),
            'expected one complete cycle case in bs_psy_get_property')
    (tmp / 'cycle.inc').write_text(cases[0])
    header = (SUPPLY / 'mtk_gauge.h').read_text()
    history = re.search(r'struct j10_history \{.*?\n\};', header, re.S)
    require(history, 'missing J10 history structure')
    rtc = re.search(r'static inline bool j10_rtc_soc_valid\(.*?\n\}', header, re.S)
    require(rtc, 'missing RTC continuity check')
    (tmp / 'history.h').write_text(history.group() + '\n')
    (tmp / 'rtc.h').write_text(rtc.group() + '\n')
    body = gauge.split('static int j10_parse_history(', 1)[1]
    (tmp / 'history.inc').write_text('static int j10_parse_history(' +
                                      body.split('static DEVICE_ATTR_WO(gm30_restore);', 1)[0])
    require('gauge->j10_history.invalid = true;' in
            gauge.split('int ncar_reset_set(', 1)[1].split('\n}', 1)[0],
            'NCAR reset leaves a live history')
    exe = tmp / 'test-cycle'
    sp.run([os.environ.get('CC', 'cc'), '-std=gnu11', '-O2', '-Wall', '-Werror',
            '-fsanitize=undefined', '-fno-sanitize-recover=all', '-I', tmp,
            HERE / 'test-cycle.c', '-o', exe], check=True)
    sp.run([exe], cwd=tmp, check=True)


def check_board(path, expected):
    def get(node, prop, fmt='s'):
        return sp.check_output(['fdtget', '-t', fmt, path, node, prop], text=True).strip()

    gauge = '/pwrap@10026000/mt6359-pmic/gauge'
    require('xiaomi,cezanne' in get('/', 'compatible').split(), 'wrong board')
    require(get('/battery', 'compatible') == 'mediatek,battery manager',
            'wrong battery manager')
    status = sp.check_output(['fdtget', '-d', 'okay', path, '/battery', 'status'], text=True)
    require(status.strip() in ('okay', 'ok'), 'disabled battery manager')
    require(get('/battery', 'mediatek,kernel-gauge', 'x') == '',
            'expected boolean mediatek,kernel-gauge')
    require(get(gauge, 'compatible') == 'mediatek,mt6359p-gauge'
            and get(gauge, 'status') in ('ok', 'okay'), 'inactive MT6359P gauge')
    require(get('/battery', 'gauge1', 'x') == get(gauge, 'phandle', 'x')
            and get(gauge, 'mediatek,battery-profile', 'x') == get('/battery', 'phandle', 'x'),
            'battery and gauge do not reference each other')
    props = sp.check_output(['fdtget', '-p', path, gauge], text=True).split()
    active = 'xiaomi,gm30-restore' in props
    if expected is not None:
        require(active == expected, 'unexpected GM30 import setting')
    if active:
        require(get(gauge, 'xiaomi,gm30-restore', 'x') == '', 'expected boolean import')
        require(get('/battery', 'R_FG_VALUE', 'u') == '5' and
                get('/battery', 'CAR_TUNE_VALUE', 'u') == '100', 'wrong J10 CAR calibration')
    print(f'PASS {path.name} J10 kernel gauge and battery profile, GM30 import={active}')
    return active


def check_ramdisk(files, active):
    # init.c consumes graphics.load from this cpio, including optional modules.
    require(b'/graphics.load\0' in files['cezanne-init'][1], 'missing J10 module loader')
    order = files['graphics.load'][1].decode().split()
    require(len(set(order)) == len(order), 'duplicate graphics.load entry')
    require('mt6359p-battery' in order and 'rtc-mt6397' in order
            and order.index('rtc-mt6397') < order.index('mt6359p-battery'),
            'missing or out-of-order RTC and battery modules')
    for name in order:
        key = f'lib/modules/{name}.ko'
        require(key in files and files[key][1].startswith(b'\x7fELF'), f'invalid {key}')
    battery = files['lib/modules/mt6359p-battery.ko'][1]
    require(b'name=mt6359p_battery\0' in battery and b'xiaomi,cezanne\0' in battery,
            'expected J10 MT6359P battery module')
    require(b'/mnt/vendor/nvcfg/fg/old_fg_data' not in files['cezanne-init'][1],
            'unexpected early GM30 reader in cezanne-init')
    if active:
        require(b'xiaomi,gm30-restore\0' in battery and b'gm30_restore\0' in battery,
                'incomplete GM30 import support in battery driver')
    # 086a linked j10-cycle into mt6359p-battery.ko, with no separate load entry.
    # j10_cycle_car_sample is the new software CAR accumulator.
    legacy = rb'j10-cycle|j10_cycle(?:s|_count|_register|_work|[.\x00])'
    for name, (_, data) in files.items():
        if name.endswith('.ko'):
            require(not re.search(legacy, name.encode() + b'\0' + data),
                    f'legacy j10-cycle in {name}')
    print(f'PASS graphics.load and {len(order)} modules, no legacy j10-cycle')


def check_vendor(path, tmp, expected):
    # J10 cezanne_v4.py emits one gzip PLATFORM fragment and a DT table.
    data = path.read_bytes()
    (magic, version, page, _, _, size, cmd, _, _, header, dt_size, _,
     table_size, count, stride, _) = struct.unpack_from('<8s5I2048sI16sIIQ4I', data)
    require((magic, version, page) == (b'VNDRBOOT', 4, 4096), 'expected J10 vendor_boot v4')
    require(b'rdinit=/cezanne-init' in cmd.split(b'\0', 1)[0].split(),
            'expected J10 ramdisk init')
    require((header, table_size, count, stride) == (2128, 108, 1, 108),
            'expected one J10 v4 fragment')
    dt = page + size + (-size % page)
    table = dt + dt_size + (-dt_size % page)
    require(table + table_size <= len(data)
            and struct.unpack_from('<3I', data, table) == (size, 0, 1),
            'invalid PLATFORM fragment')
    require(struct.unpack_from('>II', data, dt) == (0xd7b7ab1e, dt_size),
            'invalid J10 DT table')
    base = tmp / 'vendor-boot-base.dtb'
    base.write_bytes(data[dt + 64:dt + dt_size])
    active = check_board(base, expected)
    check_ramdisk(read_cpio(gzip.decompress(data[page:page + size])), active)


def main():
    args = argparse.ArgumentParser(description=__doc__,
                                   formatter_class=argparse.RawDescriptionHelpFormatter)
    args.add_argument('--dtb', type=Path, help='merged J10 DTB')
    args.add_argument('--vendor-boot', type=Path, help='J10 v4 vendor_boot.img')
    args.add_argument('--gm30-restore', action=argparse.BooleanOptionalAction,
                      help='require GM30 import enabled or disabled in the supplied image')
    opts = args.parse_args()
    with TemporaryDirectory() as work:
        tmp = Path(work)
        check_source(tmp)
        expected = opts.gm30_restore
        if opts.dtb:
            expected = check_board(opts.dtb, expected)
        if opts.vendor_boot:
            check_vendor(opts.vendor_boot, tmp, expected)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, KeyError, IndexError, OSError, EOFError, struct.error,
            zlib.error, sp.CalledProcessError) as exc:
        sys.exit(f'FAIL cycle check: {exc}')
