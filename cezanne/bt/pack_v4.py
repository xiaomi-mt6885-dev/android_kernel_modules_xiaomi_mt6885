#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build the Cezanne BT-only test image from the verified 096 v4 base."""
import argparse
import gzip
import hashlib
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile

from check_dt import check

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'wifi'))
from check_v4 import check_abi, check_order, module, ramdisk
from pack_boot import entry, read_cpio, write_cpio

BASE = 'c60e4b8bcdf42d6693f54f7d1edbee35e39998295dae32f459779c15891fcde7'
OVERLAY = '9337826a167131aedce3383771a4b74fb00945a06a18dd3175bf2631460c218c'
SHARED = {
    'emimpu': 'f7d2024a33d45e2ac931fdac7b24958a7fa1df1a839d1a5f64da4b1e784cc218',
    'connfem': 'c3c306fa4baf98d9c20b33ef9adb1064241f0916e1f86c10571ebf85721c725f',
    'conninfra': '4f440931388023fd2585afa7a4a8055f6e396f4f207722371b79711f86484286',
}
FW = {
    'conninfra.cfg': '091dc20ecf0d7259140a8b07baec5ae672eb74df0d18370320665ff82822ef99',
    'BT_FW.cfg': '7696bb23a111a4632acdcf700ff9160d8eeaac8b07239719df968c2a8bf966b7',
    'soc3_0_ram_mcu_1_1_hdr.bin': 'af9ddc7a28ea2afb5535d7a9ccac625a768c9c331c331953c1a5362177b1656e',
    'soc3_0_ram_bt_1_1_hdr.bin': 'a3889894b1941e69d0c0b47e54b549092735e77d08645d7fb8dfe3ba1f002fd3',
}
DRIVER = 'bt_drv_6885'
CACHE = 'j10-bt-fw'
LOAD = (CACHE, *SHARED, DRIVER)


def checked(path, digest):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f'unexpected input: {path}')
    return data


def align(n):
    return (n + 4095) & ~4095


def bt_dt(dt, overlay):
    if struct.unpack_from('>10I', dt) != (
            0xd7b7ab1e, len(dt), 32, 32, 1, 32, 2048, 0, len(dt)-64, 64):
        raise ValueError('unexpected J10 DT table layout')
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp) / 'base.dtb'
        merged = Path(tmp) / 'merged.dtb'
        base.write_bytes(dt[64:])
        prop = ['/consys@18000000', 'radio-support']
        sp.run(['fdtput', '-t', 's', base, *prop, 'bt'], check=True)
        sp.run(['fdtoverlay', '-i', base, '-o', merged, overlay], check=True)
        check(merged, bt_only=True)
        blob = base.read_bytes()
    table = bytearray(dt[:64])
    struct.pack_into('>I', table, 4, len(blob)+64)
    struct.pack_into('>I', table, 32, len(blob))
    return bytes(table) + blob


def pack(args):
    image = checked(args.base, BASE)
    checked(args.overlay, OVERLAY)
    old = ramdisk(image)
    size, = struct.unpack_from('<I', image, 24)
    dt_size, = struct.unpack_from('<I', image, 2100)
    start = 4096 + align(size)
    frag = start + align(dt_size)
    table = bytearray(image[frag:frag+4096])
    if any(image[frag+4096:]):
        raise ValueError('unexpected data beyond PLATFORM fragment table')
    dt = bt_dt(image[start:start+dt_size], args.overlay)
    files = read_cpio(gzip.decompress(image[4096:4096+size]))
    additions = {module(n): checked(args.shared / (n+'.ko'), sha) for n, sha in SHARED.items()}
    additions.update({'lib/firmware/'+n: checked(args.fw/n, sha) for n, sha in FW.items()})
    additions[module(CACHE)] = (args.ko / (CACHE+'.ko')).read_bytes()
    driver = (args.ko / (DRIVER+'.ko')).read_bytes()
    load = LOAD[:-1] if args.manual else LOAD
    if not args.manual:
        additions[module(DRIVER)] = driver
    if files.keys() & additions.keys() or module(DRIVER) in files:
        raise ValueError('payload overlaps the base image')
    for key, data in additions.items():
        files[key] = entry(0o100644, data)
    manifest = old['graphics.load'].rstrip(b'\n') + b'\n' + ('\n'.join(load)+'\n').encode()
    files['graphics.load'] = (files['graphics.load'][0], manifest)
    files['TRAILER!!!'] = entry(0)
    rd = gzip.compress(write_cpio(files), compresslevel=6, mtime=0)
    header = bytearray(image[:4096])
    struct.pack_into('<I', header, 24, len(rd))
    struct.pack_into('<I', header, 2100, len(dt))
    struct.pack_into('<I', table, 0, len(rd))
    data = bytes(header) + rd.ljust(align(len(rd)), b'\0') + dt.ljust(align(len(dt)), b'\0') + table
    if len(data) > len(image):
        raise ValueError('vendor_boot overflow')
    result = data.ljust(len(image), b'\0')
    actual = ramdisk(result)
    if actual != {**old, **additions, 'graphics.load': manifest}:
        raise ValueError('ramdisk verification failed')
    order = actual['graphics.load'].decode().split()
    if args.manual:
        print('Testing a later manual insertion of', DRIVER)
        actual[module(DRIVER)] = driver
        order.append(DRIVER)
    check_order(order, LOAD)
    total = check_abi(actual, order, LOAD, args.build)
    print(f'{total} matching imports, all 096 payloads retained, BT only')
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with args.out.open('xb') as dest:
        dest.write(result)
    digest = hashlib.sha256(result).hexdigest()
    checked(args.out, digest)
    print(digest, args.out)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('base', 'overlay', 'shared', 'ko', 'fw', 'build', 'out'):
        parser.add_argument('--'+key, type=Path, required=True)
    parser.add_argument('--manual', action='store_true', help='leave the HCI driver off the boot list')
    try:
        pack(parser.parse_args())
    except (ValueError, OSError, sp.CalledProcessError, struct.error) as exc:
        parser.error(str(exc))
