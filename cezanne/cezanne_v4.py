#!/usr/bin/env python3
"""Split a J10 v2 boot into a kernel-only v4 boot and one PLATFORM fragment."""
import gzip
import hashlib
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'cannon'))
from pack_boot import boot_parts, read_cpio


def pad(data):
    return data + bytes(-len(data) % 4096)


def split(data):
    if not __debug__:
        raise RuntimeError('Validation requires Python without -O')
    info, parts = boot_parts(data)
    assert info['header_version'] == 2 and info['page_size'] == 2048
    assert not info['second_size'] and 'recovery_dtbo' not in parts
    ram, dt = parts['ramdisk'], parts['dtb']
    files = read_cpio(gzip.decompress(ram))
    for name in ['cezanne-init', 'init', 'fstab.mt6885', 'graphics.load']:
        assert files[name][1]
    for mod in files['graphics.load'][1].decode().split():
        assert files['lib/modules/' + mod + '.ko'][1]
    assert struct.unpack_from('>II', dt) == (0xd7b7ab1e, len(dt))
    assert struct.unpack_from('>II', dt, 64) == (0xd00dfeed, len(dt)-64)
    assert parts['kernel'].endswith(dt[64:])
    kernel = parts['kernel'][:64-len(dt)]
    assert hashlib.sha256(kernel).hexdigest() == 'dd647ac31ce647ce98a3a2f7fc53635a4dff20e9a179f3065b6fdd18f27de53c'
    cmd = info['cmdline'].encode()
    assert len(cmd) < 2048 and b'rdinit=/cezanne-init' in cmd.split()
    ka, ra, ta, da = (int(info[k+'_addr'], 16) for k in ('kernel','ramdisk','tags','dtb'))
    bh = struct.pack('<8s4I16sI1536sI', b'ANDROID!', len(kernel), 0,
                     int(info['os_version'], 16), 1584, b'', 4, b'', 0)
    table = struct.pack('<III32s16I', len(ram), 0, 1, b'', *([0]*16))
    vh = struct.pack('<8s5I2048sI16sIIQ4I', b'VNDRBOOT', 4, 4096, ka, ra,
                     len(ram), cmd, ta, data[48:64], 2128, len(dt), da,
                     len(table), 1, 108, 0)
    assert (len(bh), len(vh)) == (1584, 2128)
    return {'boot.img': pad(bh)+pad(kernel),
            'vendor_boot.img': pad(vh)+pad(ram)+pad(dt)+pad(table)}


if __name__ == '__main__':
    source, dest = map(Path, sys.argv[1:])
    dest.mkdir(exist_ok=True, parents=True)
    for name, blob in split(source.read_bytes()).items():
        path = dest/name
        assert len(blob) <= 64 << 20
        if not path.exists():
            with path.open('xb') as f:
                f.write(blob)
        assert path.read_bytes() == blob
        print(name, len(blob), hashlib.sha256(blob).hexdigest())
