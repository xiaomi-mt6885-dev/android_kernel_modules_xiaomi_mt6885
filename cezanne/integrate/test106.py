#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the 106 readback and reject mutations in memory and temporary files."""
from pathlib import Path
import argparse
import struct
import tempfile
import pack106 as p
from pack106 import pack, require


def main(root, gki):
    img = root/'v4/vendor_boot.img'
    previous = root.parent/'all105/sco-lk/vendor_boot.img'
    layout, old = p.unpack(pack.checked(previous, p.BASE))
    disk = bytearray(img.read_bytes())
    now, actual = p.unpack(bytes(disk))
    require(layout == now, 'header, tree or table changed')
    expected = p.update(old, root, (root/'v4/graphics.load').read_bytes())
    order = p.check_files(old, actual, expected)
    files = {key: value for key, (_, value) in actual.items()}
    require(len(order) == 118 and order[-2:] == ['j10-simtray', 'j10-touchfeature'], 'added modules')
    changed = {key for key in old if files[key] != old[key][1]}
    require(changed == {'graphics.load', *map(pack.module, p.REPLACE)}, 'wrong delta')
    require(layout[1][64:] == (root/'v4/base.dtb').read_bytes(), 'tree')
    pack.checked(root/'v4/merged.dtb', p.MERGED)
    num = 0

    def reject(label, fn, reason):
        nonlocal num
        try:
            fn()
        except ValueError as error:
            if reason not in str(error):
                raise
            num += 1
            print('PASS rejected', label)
        else:
            raise RuntimeError('accepted ' + label)

    def check(seq):
        pack.check_load(files, seq, pack.PROFILES['sco-lk'])

    def check_files(modified):
        p.check_files(old, modified, expected)

    check(order)
    for key in ['j10-simtray', 'j10-touchfeature']:
        reject('missing ' + key, lambda: check_files(
            {k: v for k, v in actual.items() if k != pack.module(key)}), 'file list')
    reject('stray file', lambda: check_files(
        {**actual, 'lib/modules/extra.ko': pack.entry(0o100644, b'x')}), 'file list')
    reject('duplicate', lambda: check(order + ['j10_simtray']), 'duplicate driver')
    reject('missing SCO', lambda: check([n for n in order if n != 'mtk-btcvsd']), 'missing from')
    for left, right in [('j10-tcpm', 'j10-fsa4480'), ('j10-touchfeature', 'gt9896'),
                        ('j10-simtray', 'pinctrl-mt6885'), ('mt6885-mt6359p', 'mtk-btcvsd')]:
        seq = order.copy()
        i, j = seq.index(left), seq.index(right)
        seq[i], seq[j] = seq[j], seq[i]
        replacement = ('\n'.join(seq) + '\n').encode()
        reject(left + ' order', lambda: check_files(
            {**actual, 'graphics.load': (actual['graphics.load'][0], replacement)}), 'load order')
    sim = pack.module('j10-simtray')
    touch = pack.module('gt9896')
    for key, msg in [(sim, 'new module metadata'), (touch, 'metadata ')]:
        meta = actual[key][0].copy()
        meta[1] ^= 2
        reject(key + ' mode', lambda: check_files({**actual, key: (meta, files[key])}), msg)
    for key, msg in [(sim, 'content'), (touch, 'content'), ('cezanne-init', 'unexpected change'),
                     (pack.module('bluetooth'), 'unexpected change')]:
        reject(key + ' data', lambda: check_files(
            {**actual, key: (actual[key][0], files[key]+b'?')}), msg)
    dt = p.PAGE + pack.align(struct.unpack_from('<I', disk, 24)[0])
    table = dt + pack.align(struct.unpack_from('<I', disk, 2100)[0])
    for label, offset, needle in [
        ('v4', 8, 'single-fragment'), ('table count', 2116, 'single-fragment'),
        ('PLATFORM', table+8, 'PLATFORM'), ('DT magic', dt, 'DT table'),
        ('DT page size', dt+27, 'DT table'), ('trailing padding', -1, 'nonzero padding')
    ]:
        disk[offset] ^= 1
        reject(label, lambda: p.unpack(bytes(disk)), needle)
        disk[offset] ^= 1
    reject('truncated image', lambda: p.unpack(disk[:-1]), 'partition size')
    reject('base substitution', lambda: pack.checked(img, p.BASE), 'unexpected input')
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        ko = tmp/'j10-simtray.ko'
        ko.write_bytes(files[sim])
        crc = pack.versions('--dump-modversions', ko)['module_layout']
        pattern = struct.pack('<Q', crc) + b'module_layout\0'
        require(files[sim].count(pattern) == 1, 'expected one version record')
        bad = files[sim].replace(pattern, bytes([pattern[0]^1]) + pattern[1:])
        ko.write_bytes(bad)
        reject('modified KO digest', lambda: pack.checked(ko, p.ADD['j10-simtray'][1]),
               'unexpected input')
        reject('module_layout CRC', lambda: pack.audit(
            {**files, sim: bad}, order, p.ADD, gki), "j10-simtray: unresolved imports or CRC mismatch ['module_layout']")
    print('PASS test106 content, metadata, board, manifest and', num, 'rejection cases')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('gki', type=Path)
    args = parser.parse_args()
    main(args.root, args.gki)
