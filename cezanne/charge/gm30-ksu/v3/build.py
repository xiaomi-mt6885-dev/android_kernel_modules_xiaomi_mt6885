#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build or verify the standalone Cezanne GM30 v3 KernelSU ZIP."""
import argparse
import hashlib
import os
from io import BytesIO
from pathlib import Path
import stat
import subprocess as sp
from tempfile import TemporaryDirectory
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

HERE = Path(__file__).resolve().parent
MODES = {'module.prop': 0o644, 'service.sh': 0o700, 'customize.sh': 0o644, 'boot-completed.sh': 0o700,
         'skip_mount': 0o644, 'gm30-restore': 0o700}


def payload(tmp):
    binary = tmp / 'gm30-restore'
    sp.run([os.environ.get('ARM64_CC', 'aarch64-linux-gnu-gcc'), '-static', '-Os',
            '-s', '-Wall', '-Wextra', '-Werror', 'main.c', '-o', binary],
           cwd=HERE, check=True)
    raw = binary.read_bytes()
    if (raw[:6] != b'\x7fELF\x02\x01' or raw[18:20] != b'\xb7\0' or
            b'INTERP' in sp.check_output(['readelf', '-lW', binary]) or
            b'/mnt/vendor/nvcfg/fg/old_fg_data\0' not in raw or
            b'/sys/class/power_supply/battery/cycle_count\0' not in raw or
            b'/sys/class/power_supply/mtk-gauge/gm30_restore\0' not in raw):
        raise ValueError('expected static ARM64 J10 importer')
    files = {'gm30-restore': raw, 'skip_mount': b''}
    for name in MODES.keys() - files.keys():
        files[name] = (HERE / name).read_bytes()
        if name.endswith('.sh'):
            sp.run(['sh', '-n', HERE / name], check=True)
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('zip', type=Path)
    parser.add_argument('--verify', action='store_true', help='compare with a fresh build')
    args = parser.parse_args()
    with TemporaryDirectory() as tmp:
        files = payload(Path(tmp).resolve())
    buf = BytesIO()
    with ZipFile(buf, 'w') as archive:
        for name, mode in MODES.items():
            info = ZipInfo(name)
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | mode) << 16
            archive.writestr(info, files[name], compress_type=ZIP_DEFLATED)
    if not args.verify:
        with args.zip.open('xb') as dest:
            dest.write(buf.getvalue())
    if args.zip.read_bytes() != buf.getvalue():
        raise ValueError('ZIP differs from fresh build')
    with ZipFile(args.zip) as archive:
        if sorted(archive.namelist()) != sorted(MODES):
            raise ValueError('unexpected module contents')
        for info in archive.infolist():
            name = info.filename
            if (info.external_attr >> 16 != stat.S_IFREG | MODES[name] or
                    archive.read(info) != files[name]):
                raise ValueError('wrong mode or content for ' + name)
            print(f'{MODES[name]:04o}', hashlib.sha256(files[name]).hexdigest(), name)
    print('PASS', hashlib.sha256(args.zip.read_bytes()).hexdigest(), args.zip)


if __name__ == '__main__':
    main()
