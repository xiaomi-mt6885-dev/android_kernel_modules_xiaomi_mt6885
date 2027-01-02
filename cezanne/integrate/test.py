#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Read all six outputs. No module loads or writes to the artifact directories."""
from pathlib import Path
import argparse
import struct
import subprocess as sp
import tempfile

import pack


def require(value, message):
    if not value:
        raise ValueError(message)


def rejected(func, needle):
    try:
        func()
    except ValueError as error:
        if needle not in str(error):
            raise
        print('PASS rejected', needle)
    else:
        raise ValueError('unexpected acceptance ' + needle)


def inspect(args, old, profile, tmp):
    directory = args.artifacts / profile
    targets = pack.PROFILES[profile]
    manifest = {p: digest for digest, p in
                (line.split() for line in (directory/'SHA256SUMS').read_text().splitlines())}
    require(set(manifest) == {'vendor_boot.img', 'base.dtb', 'merged.dtb', 'graphics.load'},
            'unexpected checksum inventory')
    for name, digest in manifest.items():
        pack.checked(directory / name, digest)
    image = (directory/'vendor_boot.img').read_bytes()
    require(len(image) == args.base.stat().st_size, 'image size')
    files = pack.ramdisk(image)
    order = files['graphics.load'].decode().split()
    original = old['graphics.load'].decode().split()
    require([n for n in order if n in original] == original, 'baseline order')
    require(len(order) == dict(radio=102, board=109, extended=111, combined=115, sco=116)[profile.removesuffix('-lk')],
            'unexpected number of modules')
    require(files['graphics.load'] == (directory/'graphics.load').read_bytes(), 'manifest mismatch')
    changes = {pack.module(n): (args.artifacts/folder/(n+'.ko')).read_bytes()
               for n, folder in targets.items()}
    require(changes.keys() & old.keys() == {pack.module(n) for n in pack.REPLACE & targets.keys()},
            'replacement list')
    require(files == {**old, **changes, 'graphics.load': files['graphics.load']},
            'ramdisk mismatch or unapproved addition')
    require(not any(n.startswith(('j10-bq', 'j10-mcupm', 'j10-fgd', 'j10-lvts', 'j10-af',
                                  'j10-imx682', 'j10-drv8846', 'j10-vcu', 'j10-mmopp')) for n in order),
            'manual tool in boot image')
    start = 4096 + pack.align(struct.unpack_from('<I', image, 24)[0])
    size = struct.unpack_from('<I', image, 2100)[0]
    require(struct.unpack_from('>10I', image, start) ==
            (0xd7b7ab1e, size, 32, 32, 1, 32, 2048, 0, size-64, 64), 'bad DT header')
    require(image[start+64:start+size] == (directory/'base.dtb').read_bytes(), 'wrong base DTB')
    merged = tmp/'read.dtb'
    sp.run(['fdtoverlay', '-i', directory/'base.dtb', '-o', merged, args.overlay], check=True)
    require(merged.read_bytes() == (directory/'merged.dtb').read_bytes(), 'merged DTB mismatch')
    pack.validate_tree(merged, profile)
    pack.audit(files, order, targets, args.gki)
    print('PASS', profile, manifest['vendor_boot.img'], flush=True)
    return files, order


def negatives(args, tmp, files, order):
    targets = pack.PROFILES['sco']
    check = lambda seq: pack.check_load(files, seq, targets)
    rejected(lambda: check(order + ['j10_pwm']), 'duplicate driver')
    rejected(lambda: check([n for n in order if n != 'j10-irtx']), 'missing from graphics.load')
    rejected(lambda: pack.check_load(dict(files, **{'lib/modules/stray.ko': b'?'}), order, targets),
             'unlisted modules')
    for a, b, why in [('mtk-btcvsd', 'mt6885-mt6359p', 'BTCVSD'),
                      ('j10-pwm', 'j10-irtx', 'j10-irtx'),
                      ('j10-adsp-memory', 'j10-audio-ipi', 'j10-audio-ipi'),
                      ('j10-scp-memory', 'j10-vow-ipi', 'j10-vow-ipi')]:
        seq = order.copy()
        i, j = seq.index(a), seq.index(b)
        seq[i], seq[j] = b, a
        rejected(lambda: check(seq), why)
    # Corrupt one import CRC in a temporary ELF copy, preserving its vermagic and name.
    ko = tmp/'j10-pwm.ko'
    path = pack.module('j10-pwm')
    ko.write_bytes(files[path])
    crc = pack.versions('--dump-modversions', ko)['module_layout']
    needle = struct.pack('<Q', crc) + b'module_layout\0'
    require(files[path].count(needle) == 1, 'unexpected module version layout')
    bad = files[path].replace(needle, bytes([needle[0] ^ 1]) + needle[1:])
    rejected(lambda: pack.audit({**files, path: bad}, order, targets, args.gki),
             "j10-pwm: unresolved imports or CRC mismatch ['module_layout']")
    for node, key, fmt, values in [
        ('/consys@18000000', 'radio-support', 's', 'bt gps'),
        (pack.gps.GPS, 'memory-region', 'x', '0'),
        (pack.io.IR, 'pwms', 'x', '1 0 2 0'),
        (pack.io.NFC, 'qcom,nq-irq', 'x', '1 f 0'),
        ('/mtk-btcvsd-snd@18830000', 'mediatek,offset', 'x', 'f00 800 140 144 14c'),
        (pack.io.CONNECTOR, 'sink-pdos', 'x', '1'),
        ('/adsp_common@10800000', 'adsp-rsv-audio', 'x', '1000')]:
        tree = tmp/'broken.dtb'
        tree.write_bytes((args.artifacts/'sco/merged.dtb').read_bytes())
        sp.run(['fdtput', '-t', fmt, tree, node, key, *values.split()], check=True)
        if key in ('sink-pdos', 'adsp-rsv-audio'):
            try:
                pack.validate_tree(tree, 'sco')
            except sp.CalledProcessError as error:
                require(str(error.cmd[-2]).endswith(
                    'pd/check_dt.py' if key == 'sink-pdos' else 'audio-dsp/check.py'), 'unexpected validator')
                print('PASS rejected', key)
            else:
                raise ValueError(f'accepted {key}')
        else:
            rejected(lambda: pack.validate_tree(tree, 'sco'), key)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('base', 'overlay', 'artifacts', 'gki'):
        parser.add_argument('--'+name, type=Path, required=True)
    args = parser.parse_args()
    old = pack.ramdisk(pack.checked(args.base, pack.BASE))
    pack.checked(args.overlay, pack.OVERLAY)
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        for profile in pack.PROFILES:
            files, order = inspect(args, old, profile, tmp)
        first = pack.ramdisk((args.artifacts/'sco/vendor_boot.img').read_bytes())
        require(first.keys() == files.keys() and
                {n for n in first if first[n] != files[n]} == {pack.module('j10-adsp-memory')},
                'sco-lk must change only the ADSP memory driver')
        negatives(args, tmp, files, order)
    print('PASS all 6 images and 15 rejection cases')
