#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build or verify the Cezanne media heap v3 KernelSU ZIP."""
import argparse
import hashlib
import io
import os
from pathlib import Path
import stat
import subprocess as sp
from tempfile import TemporaryDirectory
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

HERE = Path(__file__).resolve().parent
MODES = {'module.prop': 0o644, 'customize.sh': 0o644, 'skip_mount': 0o644,
         'post-fs-data.sh': 0o700, 'service.sh': 0o700, 'boot-completed.sh': 0o700,
         'apply.sh': 0o700, 'heap-permissions': 0o700}


def build():
    with TemporaryDirectory() as tmp:
        exe = Path(tmp).resolve() / 'heap-permissions'
        sp.run([os.environ.get('ARM64_CC', 'aarch64-linux-gnu-gcc'), '-static',
                '-std=c11', '-Os', '-s', '-Wall', '-Wextra', '-Werror',
                'main.c', '-o', exe], cwd=HERE, check=True)
        raw = exe.read_bytes()
        if (raw[:6] != b'\x7fELF\x02\x01' or raw[18:20] != b'\xb7\0' or
                b'INTERP' in sp.check_output(['readelf', '-lW', exe])):
            raise ValueError('expected static ARM64 helper')
    files = {'skip_mount': b'', 'heap-permissions': raw}
    buf = io.BytesIO()
    with ZipFile(buf, 'w') as archive:
        for name, mode in MODES.items():
            if name.endswith('.sh'):
                sp.run(['sh', '-n', HERE / name], check=True)
            info = ZipInfo(name)
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | mode) << 16
            data = files[name] if name in files else (HERE / name).read_bytes()
            archive.writestr(info, data, compress_type=ZIP_DEFLATED)
    return buf.getvalue()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('zip', type=Path)
    parser.add_argument('--verify', action='store_true', help='compare with a fresh build')
    args = parser.parse_args()
    data = build()
    if not args.verify:
        with args.zip.open('xb') as dest:
            dest.write(data)
    if args.zip.read_bytes() != data:
        raise ValueError('ZIP differs from fresh build')
    with ZipFile(args.zip) as archive:
        if archive.testzip() or archive.namelist() != list(MODES):
            raise ValueError('invalid archive')
    print('PASS', hashlib.sha256(data).hexdigest(), args.zip)


if __name__ == '__main__':
    main()
