#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Offline Cezanne 106. Only accept the tested 105 sco-lk and exact candidates."""
import argparse
import gzip
import hashlib
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile

import pack

BASE = '0de76a0a739c86f36255b876f1b88ca8b32a42773f658c91b6cdd8a331e1cfed'
MERGED = '9d6260cac6a26fe1ab22decbe2e36d4c35fd541e393810d9a6c23950f50252c3'
REPLACE = {
    'gt9896': ('touch/ko', '3a9269e0eec4a9214d1f5f2758472a6563cf214200e95fa4d8758cec01783a4b'),
    'mt6359p-battery': ('fgd', '31d596124f72deae9bd29aeefe1d345424fdd6d2b20f25db79db6bbdb6b3a2dc'),
    'j10-camera-idle': ('cam-followup/idle', '6a81da21b156c54440b8a801381166f9c55d0db02328d83e7669eaca5534df01'),
    'j10-cam-aux': ('cam-followup/aux', '97c2ac3b45e89c4224a7f6d31cca9695c44d652874189ebfba2590adb70e2fa0'),
    'j10-fsa4480': ('typec-next/ko', 'cebce89ce3bb74264c9946c40a6544c9589ab61144414003f9e9f5d42931e9bf'),
    'gps_drv_dl_v010': ('gps/ko', '8a789c4474843e881cb12fda1a1bffc6e52b4037f0a85a7276a45cd9b4491dbe'),
}
ADD = {
    'j10-simtray': ('simtray/ko', 'd28b212c1c7044bac1d39cd5619aa1a20a0e48ff8491bc72ea807a19f9df92e4'),
    'j10-touchfeature': ('touch/ko', 'eb9e06fa426738892103c74cca11f66afbb45e457aad5aafde33f3337bd6ab8f'),
}
PAGE = 4096


def require(condition, msg):
    if not condition:
        raise ValueError(msg)


def unpack(image):
    require(len(image) == 64 * 1024 * 1024, 'partition size')
    pack.ramdisk(image)  # v4 single PLATFORM, init, command line and cpio checks
    size, = struct.unpack_from('<I', image, 24)
    length, = struct.unpack_from('<I', image, 2100)
    dt = PAGE + pack.align(size)
    table = dt + pack.align(length)
    require(not any(image[PAGE+size:dt]) and not any(image[dt+length:table])
            and not any(image[table+108:]), 'nonzero padding')
    tree = image[dt:dt+length]
    require(struct.unpack_from('>10I', tree) ==
            (0xd7b7ab1e, length, 32, 32, 1, 32, 2048, 0, length-64, 64), 'DT table')
    data = gzip.decompress(image[PAGE:PAGE+size])
    files = pack.read_cpio(data)
    require(pack.write_cpio({**files, 'TRAILER!!!': pack.entry(0)}) == data, 'noncanonical cpio')
    # Normalize only the two fields whose value depends on compressed size.
    header = image[:24] + bytes(4) + image[28:PAGE]
    fragment = bytes(4) + image[table+4:table+PAGE]
    return (header, tree, fragment), files


def assemble(layout, files):
    header, tree, fragment = map(bytearray, layout)
    data = pack.write_cpio({**files, 'TRAILER!!!': pack.entry(0)})
    rd = gzip.compress(data, compresslevel=6, mtime=0)
    struct.pack_into('<I', header, 24, len(rd))
    struct.pack_into('<I', fragment, 0, len(rd))
    raw = bytes(header) + rd.ljust(pack.align(len(rd)), b'\0')
    raw += tree.ljust(pack.align(len(tree)), b'\0') + fragment
    require(len(raw) <= 64 * 1024 * 1024, 'vendor_boot overflow')
    return raw.ljust(64 * 1024 * 1024, b'\0')


def update(old, artifacts, manifest):
    files = old.copy()
    for name, (sub, digest) in {**REPLACE, **ADD}.items():
        key = pack.module(name)
        require((name in REPLACE) == (key in old), 'unexpected module ' + name)
        data = pack.checked(artifacts / sub / (name + '.ko'), digest)
        if name in REPLACE:
            require(old[key][1] != data, 'unchanged ' + name)
            files[key] = old[key][0], data
        else:
            files[key] = pack.entry(0o100644, data)
    files['graphics.load'] = old['graphics.load'][0], manifest
    return files


def check_files(old, actual, targets):
    order = old['graphics.load'][1].decode().splitlines()
    require(len(order) == 116, 'baseline count')
    order.remove('j10-fsa4480')
    order.insert(order.index('j10-tcpm'), 'j10-fsa4480')
    order.extend(ADD)
    require(actual['graphics.load'][1] == ('\n'.join(order) + '\n').encode(), 'load order')
    require(list(actual) == [*old, *(pack.module(n) for n in ADD)], 'file list')
    for key, (meta, data) in actual.items():
        if key in old:
            prev = old[key][0]
            require(meta[:6] + meta[7:] == prev[:6] + prev[7:], 'metadata ' + key)
        else:
            require(meta[1:6] == [0o100644, 0, 0, 1, 0] and not any(meta[7:11]), 'new module metadata')
        if key not in {pack.module(n) for n in (*REPLACE, *ADD)} and key != 'graphics.load':
            require(data == old[key][1], 'unexpected change ' + key)
        require(data == targets[key][1], 'content ' + key)
    return order


def check_kmi(files, order, gki, tmp):
    abi = set((gki/'out/abi_symbollist.raw').read_text().split())
    abi &= set((gki/'dl/abi_symbollist.raw').read_text().split())
    abi.add('module_layout')
    exports = set()
    exceptions = {}
    for name in (*pack.EARLY, *order):
        path = tmp / (name + '.ko')
        path.write_bytes(files[pack.module(name)])
        imports = pack.versions('--dump-modversions', path)
        bad = imports.keys() - exports - abi
        if bad:
            require(name not in REPLACE and name not in ADD, f'{name} KMI: {sorted(bad)}')
            exceptions[name] = sorted(bad)
        exports.update(pack.versions('--show-exports', path))
    require(exceptions == {'bluetooth': ['__skb_tstamp_tx', 'disable_delayed_work',
                                        'ida_find_first_range', 'scm_recv']}, 'baseline KMI changed')
    print('KMI checked on both lists, unchanged module exceptions:', exceptions)


def build(args):
    source = pack.checked(args.base, BASE)
    pack.checked(args.overlay, pack.OVERLAY)
    layout, old = unpack(source)
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        base, merged = tmp/'base.dtb', tmp/'merged.dtb'
        base.write_bytes(layout[1][64:])
        sp.run(['fdtoverlay', '-i', base, '-o', merged, args.overlay], check=True)
        merged_blob = pack.checked(merged, MERGED)
        pack.validate_tree(merged, 'sco-lk')
        before, after = tmp/'before', tmp/'after'
        before.write_bytes(old['graphics.load'][1])
        sp.run([sys.executable, '-B', pack.ROOT/'typec-audio/check_board.py',
                merged, before, after], check=True)
        manifest = after.read_bytes()
        require(manifest == (args.artifacts/'typec-next/graphics.load').read_bytes(),
                'FSA built with incorrect baseline')
        manifest += ''.join(name+'\n' for name in ADD).encode()
        expected = update(old, args.artifacts, manifest)
        image = assemble(layout, expected)
        if args.verify:
            require((args.out/'vendor_boot.img').read_bytes() == image, 'image differs from rebuild')
        current, actual = unpack(image)
        require(layout == current, 'header, DT or PLATFORM changed')
        order = check_files(old, actual, expected)
        files = {key: data for key, (_, data) in actual.items()}
        targets = {**REPLACE, **ADD}
        pack.check_load(files, order, pack.PROFILES['sco-lk'])
        pack.audit(files, order, targets, args.gki)
        check_kmi(files, order, args.gki, tmp)
        result = {'vendor_boot.img': image, 'graphics.load': manifest,
                  'base.dtb': base.read_bytes(), 'merged.dtb': merged_blob}
    checks = ''.join(hashlib.sha256(data).hexdigest()+'  '+name+'\n'
                     for name, data in result.items())
    result['SHA256SUMS'] = checks.encode()
    if not args.verify:
        args.out.mkdir(parents=True, exist_ok=False)
    for name, data in result.items():
        path = args.out/name
        if not args.verify:
            with path.open('xb') as f:
                f.write(data)
        require(path.read_bytes() == data, 'readback ' + name)
    print('Verified rebuild' if args.verify else 'Built', checks, 'Offline only')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('base', 'overlay', 'artifacts', 'gki', 'out'):
        parser.add_argument('--'+option, type=Path, required=True)
    parser.add_argument('--verify', action='store_true')
    build(parser.parse_args())
