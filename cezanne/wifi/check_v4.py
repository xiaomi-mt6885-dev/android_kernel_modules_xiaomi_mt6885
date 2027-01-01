#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check a Cezanne v4 WLAN load list and its symbol versions without loading it."""
import argparse
import gzip
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'cannon'))
from pack_boot import read_cpio

WLAN = ('emimpu', 'connfem', 'conninfra', 'wmt_chrdev_wifi', 'wlan_drv_gen4m')
# These prerequisites are not all represented in modinfo (DT, clocks and init).
BEFORE = {
    'conn-clock': ('mt6359p-regulator',),
    'cfg80211': ('rfkill',),
    'conninfra': ('emimpu', 'conn-clock', 'ccci_md_all', 'mtk_disp_notify'),
    'wmt_chrdev_wifi': ('conninfra',),
    'wlan_drv_gen4m': ('wmt_chrdev_wifi', 'connfem', 'cfg80211'),
    'j10-btif-clock': ('i2c-clock',),
    'btif_drv': ('j10-btif-clock',),
    'bluetooth': ('rfkill',),
    'bt_drv_6885': ('conninfra', 'connfem', 'btif_drv', 'bluetooth'),
}


def ramdisk(image):
    def aligned(n):
        return (n + 4095) & ~4095

    # Locate the table from the header. A full partition dump has zero padding.
    magic, version, page, _, _, size = struct.unpack_from('<8s5I', image)
    header, dt, _, table, count, stride, config = struct.unpack_from('<IIQ4I', image, 2096)
    if ((magic, version, page, header) != (b'VNDRBOOT', 4, 4096, 2128) or
            (table, count, stride, config) != (108, 1, 108, 0)):
        raise ValueError('expected a single-fragment J10 v4 image')
    offset = page + aligned(size) + aligned(dt)
    if (not dt or len(image) < offset + table or
            struct.unpack_from('<III', image, offset) != (size, 0, 1)):
        raise ValueError('bad PLATFORM fragment')
    files = read_cpio(gzip.decompress(image[page:page + size]))
    if (b'rdinit=/cezanne-init' not in image[28:2076].split(b'\0')[0].split()
            or not files.get('cezanne-init', (None, None))[1] or 'graphics.load' not in files):
        raise ValueError('missing J10 first-stage loader or its manifest')
    return {path: data for path, (_, data) in files.items()}


def module(name):
    if not re.fullmatch(r'[a-zA-Z0-9_-]{1,63}', name):
        raise ValueError(f'invalid load-list entry {name!r}')
    return f'lib/modules/{name}.ko'


def check_order(names, required):
    if len(set(n.replace('-', '_') for n in names)) != len(names):
        raise ValueError('duplicate driver in graphics.load')
    missing = [n for n in required if n not in names]
    if missing:
        raise ValueError('missing from graphics.load: ' + ', '.join(missing))
    for i, name in enumerate(names):
        for dep in BEFORE.get(name, ()):
            if dep not in names[:i]:
                raise ValueError(f'{name} requires {dep} earlier in graphics.load')


def versions(opt, ko):
    result = subprocess.run(['modprobe', opt, ko], capture_output=True, text=True,
                            env={**os.environ, 'LC_ALL': 'C'})
    if result.returncode:
        # kmod also returns ENODATA for modules without an export section.
        if (opt == '--show-exports' and 'No data available' in result.stderr
                and b'__ksymtab' not in ko.read_bytes()):
            return {}
        raise ValueError(f'{ko.name} {opt}: {result.stderr.strip()}')
    return {sym: int(crc, 16) for crc, sym in
            (row.split()[:2] for row in result.stdout.splitlines())}


def check_abi(files, names, targets, build):
    release = (build / 'include/config/kernel.release').read_text().strip()
    exports = {}
    for row in (build / 'Module.symvers').read_text().splitlines():
        crc, sym, owner, *_ = row.split()
        if owner == 'vmlinux':
            exports[sym] = int(crc, 16)
    loaded = set()
    total = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name in names:
            ko = Path(tmp) / (name + '.ko')
            ko.write_bytes(files[module(name)])

            def field(key):
                return subprocess.check_output(['modinfo', '-F', key, ko], text=True).strip()

            internal = field('name')
            if internal != name.replace('-', '_') or field('vermagic').partition(' ')[0] != release:
                raise ValueError(f'{name} module name or kernel release mismatch')
            if name in targets:
                missing = set(filter(None, field('depends').split(','))) - loaded
                if missing:
                    raise ValueError(f'{name} missing dependencies {sorted(missing)}')
                imports = versions('--dump-modversions', ko)
                if not imports:
                    raise ValueError(f'no versioned imports in {name}')
                bad = sorted(s for s, crc in imports.items() if exports.get(s) != crc)
                if bad:
                    raise ValueError(f'{name} unresolved or wrong CRC: {bad[:8]}')
                print(f'{name} matched {len(imports)} imports')
                total += len(imports)
            loaded.add(internal)
            symbols = versions('--show-exports', ko)
            duplicates = exports.keys() & symbols.keys()
            if duplicates:
                raise ValueError(f'{name} duplicate exports: {sorted(duplicates)[:8]}')
            exports.update(symbols)
    return total


def audit(files, build, candidates=None, bt=False):
    targets = WLAN + (('bt_drv_6885',) if bt else ())
    names = files['graphics.load'].decode().split()
    for n in names:
        if not files.get(module(n)):
            raise ValueError(f'graphics.load names missing file {module(n)}')
    if candidates:
        files = files.copy()
        for name in targets:
            key = module(name)
            if name in names:
                continue
            if key not in files:
                files[key] = (candidates / (name + '.ko')).read_bytes()
            names.append(name)
            print(f'simulating append of {name}')
    check_order(names, targets)
    total = check_abi(files, names, targets, build)
    mode = 'simulation only' if candidates else 'image'
    print(f'{mode} matched {total} imports in {len(targets)} modules. Hardware untested.')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('image', type=Path)
    p.add_argument('build', type=Path, help='matching ACK kernel output with Module.symvers')
    p.add_argument('--bt', action='store_true', help='also require bt_drv_6885')
    p.add_argument('--simulate', type=Path, help='model missing drivers from this directory in memory')
    args = p.parse_args()
    try:
        audit(ramdisk(args.image.read_bytes()), args.build, args.simulate, args.bt)
    except (OSError, EOFError, ValueError, struct.error, subprocess.CalledProcessError) as err:
        p.error(str(err))


if __name__ == '__main__':
    main()
