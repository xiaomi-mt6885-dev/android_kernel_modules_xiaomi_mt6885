#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build and read back an offline J10 v4 candidate from the tested 104 image."""
import argparse
import gzip
import hashlib
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / d) for d in ('bt', 'gps', 'peripherals', 'imgsensor')]
from pack_v4 import LOAD, OVERLAY, align, checked
from check_v4 import check_order, module, ramdisk, versions
from pack_boot import entry, read_cpio, write_cpio
import check_dt
sys.path.insert(0, str(ROOT))
from gps import dt as gps
import patch_dt as io
import imgsensor_dt as camera

# init.c loads these before reading graphics.load on the normal UFS boot path.
EARLY = ('mtk_wdt', 'cezanne-early', 'rpmb-mtk-core', 'ufs-mt6885',
         'phy-mtk-tphy', 'mtu3', 'isee')
BASE = '5778f05cfceb67dbd89cbfd1ae6d248e0824c0d3979b4832aea7e88e5a5ddfb3'
RADIO = {'gps_drv_dl_v010': 'gps/ko', 'fmradio_drv_connac2x': 'fm105/ko'}
BOARD = {
    'j10-pwm': 'peripherals/ko', 'j10-irtx': 'peripherals/ko',
    'j10-cam-cal': 'camera/cal', 'j10-sen-idle': 'camera/idle',
    'j10-camera-idle': 'camera/idle', 'j10-dvfs': 'pm', 'j10-dvfsp': 'pm',
}
EXTRA = {
    'i2c-clock': 'peripherals/ko', 'j10-nq-nci': 'peripherals/ko',
    'j10-fsa4480': 'peripherals/ko',
}
COMBINED = {
    'j10-cam-aux': 'camera/aux', 'j10-adsp-memory': 'audio-dsp/ko',
    'j10-audio-ipi': 'audio-dsp/ko', 'j10-vow-ipi': 'audio-dsp/ko',
}
SCO = {'mtk-btcvsd': 'btcvsd/ko', 'mt6885-mt6359p': 'btcvsd/ko'}
REPLACE = {'i2c-clock', 'mt6885-mt6359p'}
PROFILES = {'radio': RADIO, 'board': {**RADIO, **BOARD},
            'extended': {**RADIO, **BOARD, **EXTRA},
            'combined': {**RADIO, **BOARD, **EXTRA, **COMBINED},
            'sco': {**RADIO, **BOARD, **EXTRA, **COMBINED, **SCO}}
# Reproduce the in-place fix tested on the first 105 boot, one changed KO.
PROFILES['sco-lk'] = {**PROFILES['sco'], 'j10-adsp-memory': 'audio-dsp-lk/ko'}
PRE = {
    'gps_drv_dl_v010': ('conninfra',), 'fmradio_drv_connac2x': ('conninfra',),
    'j10-irtx': ('j10-pwm', 'pinctrl-mt6885'),
    'j10-cam-cal': ('i2c-mt65xx',), 'j10-camera-idle': ('cez-fan53870', 'i2c-mt65xx'),
    'j10-sen-idle': ('cez-fan53870',), 'j10-nq-nci': ('i2c-clock', 'i2c-mt65xx', 'pinctrl-mt6885'),
    'j10-fsa4480': ('i2c-mt65xx',),
    'j10-cam-aux': ('i2c-mt65xx', 'j10-camera-idle'),
    'j10-audio-ipi': ('j10-adsp-memory',), 'j10-vow-ipi': ('j10-scp-memory',),
    'j10-dvfsp': ('j10-dvfs', 'mt6315-regulator', 'mt6359p-regulator'),
}


def validate_tree(tree, profile):
    check_dt.check(tree)
    gps.check(tree)
    sp.run([sys.executable, '-E', '-B', ROOT / 'charge/pd/check_dt.py', tree], check=True)
    if 'j10-cam-aux' in PROFILES[profile]:
        for script in ('camera-hal/aux/verify.py', 'audio-dsp/check.py'):
            sp.run([sys.executable, '-E', '-B', ROOT / script, tree], check=True)
    check = lambda node, key, val, kind='x': gps.expect(tree, node, key, val, kind)
    if 'mtk-btcvsd' in PROFILES[profile]:
        node = '/mtk-btcvsd-snd@18830000'
        check(node, 'compatible', 'mediatek,mtk-btcvsd-snd', 's')
        check(node, 'reg', '0 18830000 0 2000 0 18840000 0 20000')
        check(node, 'interrupts', '0 175 4')
        check(node, 'mediatek,offset', 'f00 800 140 144 148')
        check(node, 'disable_write_silence', '1')
        check(node, 'mediatek,infracfg', gps.get(tree, '/infracfg_ao@10001000', 'phandle'))
        if 'status' in gps.props(tree, node):
            check(node, 'status', 'okay', 's')
    check('/consys@18000000', 'radio-support', ' '.join(f'{b:x}' for b in b'bt\0fm\0gps\0'), 'bx')
    fm = '/fm@18000000'
    check(fm, 'compatible', 'mediatek,fm', 's')
    for key, val in [('family-id', '6885'), ('host-id', '6885'), ('conn-id', '2001'),
                     ('interrupts', '0 17c 4')]:
        check(fm, key, val)
    if 'status' in gps.props(tree, fm):
        check(fm, 'status', 'okay', 's')
    if profile == 'radio':
        return
    camera.check(tree)
    for bus, n, addr in [(2, 0, 0x50), (4, 1, 0x54), (8, 3, 0x52), (4, 4, 0x51)]:
        parent = gps.get(tree, '/aliases', f'i2c{bus}', 's')
        check(parent, 'compatible', 'mediatek,mt6873-i2c', 's')
        node = parent + f'/camera_eeprom{n}@{addr:x}'
        check(node, 'compatible', 'mediatek,camera_eeprom', 's')
        check(node, 'reg', f'{addr:x}')
        for obj in [node, parent]:
            if 'status' in gps.props(tree, obj):
                check(obj, 'status', 'okay', 's')
    check('/dvfsp@0011bc00', 'compatible', 'mediatek,mt6885-dvfsp', 's')
    check(io.PWM, 'compatible', 'xiaomi,cezanne-pwm', 's')
    check(io.PWM, '#pwm-cells', '3')
    ph = gps.get(tree, io.PWM, 'phandle')
    if gps.handles(tree).count(int(ph, 16)) != 1:
        raise ValueError('PWM phandle collision')
    check(io.IR, 'pwms', f'{ph} 0 {26310:x} 0')
    check(io.IR, 'compatible', 'xiaomi,cezanne-irtx', 's')
    check(io.IR, 'pwm_ch', '0')
    check(io.IR, 'status', 'okay', 's')
    check(io.IR, 'pinctrl-names', 'irtx_gpio_led_default irtx_gpio_led_set', 's')
    if 'j10-nq-nci' not in PROFILES[profile]:
        return
    check(io.I2C, 'compatible', 'mediatek,mt6873-i2c', 's')
    check('/aliases', 'i2c6', io.I2C, 's')
    check(io.I2C, 'status', 'okay', 's')
    check(io.I2C, 'clock-frequency', f'{400000:x}')
    check(io.NFC, 'compatible', 'qcom,nq-nci', 's')
    check(io.NFC, 'reg', '28')
    check(io.NFC, 'interrupts', 'b 4 b 0')
    ctrl = gps.get(tree, '/pinctrl', 'phandle')
    for name, gpio in [('irq', 11), ('ven', 18), ('firm', 10), ('clkreq', 17)]:
        check(io.NFC, 'qcom,nq-' + name, f'{ctrl} {gpio:x} 0')
    check(io.NFC, 'pinctrl-0', gps.get(tree, '/pinctrl/nfc_default', 'phandle'))
    check('/pinctrl/nfc_default/pins_cmd_dat', 'pinmux', '1101')
    check(io.FSA, 'compatible', 'mediatek,fsa4480-audioswitch', 's')
    check(io.FSA, 'reg', '42')
    if 'mode-switch' in gps.props(tree, io.FSA):
        raise ValueError('unexpected TCPM dependency')


def check_load(files, order, targets):
    check_order(order, (*LOAD, *targets))
    expected = {module(n) for n in (*EARLY, *order)}
    present = {name for name in files if name.startswith('lib/modules/') and name.endswith('.ko')}
    if present != expected or set(EARLY) & set(order):
        raise ValueError(f'unexpected early or unlisted modules {present ^ expected}')
    if any('wlan' in key.lower() or 'wifi' in key.lower() for key in files if key.endswith('.ko')):
        raise ValueError('excluded radio module')
    if 'mtk-btcvsd' in targets and order.index('mtk-btcvsd') >= order.index('mt6885-mt6359p'):
        raise ValueError('BTCVSD platform must precede the machine')
    for i, key in enumerate(order):
        if not files.get(module(key)):
            raise ValueError(f'missing module {key}')
        if not set(PRE.get(key, ())).issubset(order[:i]):
            raise ValueError(f'bad load order for {key}')


def audit(files, order, targets, gki):
    """Use the exports of the actual previously loaded modules, including ConnV2."""
    check_load(files, order, targets)
    loaded, symbols, counts = set(), {}, {}
    release = (gki / 'out/include/config/kernel.release').read_text().strip()
    for sub in ('out', 'out-vendor'):
        build = gki / sub
        if (build / 'include/config/kernel.release').read_text().strip() != release:
            raise ValueError('inconsistent kernel release')
        table = {}
        for row in (build / 'Module.symvers').read_text().splitlines():
            crc, sym, owner, *_ = row.split()
            if owner == 'vmlinux':
                table[sym] = int(crc, 16)
        if sub == 'out':
            symbols = table
        else:
            symbols = {k: v for k, v in symbols.items() if table.get(k) == v}
    magic = release + ' SMP preempt mod_unload modversions aarch64'
    with tempfile.TemporaryDirectory() as tmp:
        for name in (*EARLY, *order):
            ko = Path(tmp) / (name + '.ko')
            ko.write_bytes(files[module(name)])
            def field(key):
                return sp.check_output(['modinfo', '-F', key, ko], text=True).strip()
            if field('name') != name.replace('-', '_') or field('vermagic') != magic:
                raise ValueError(f'{name}: unexpected name or vermagic')
            # kmod prints module filenames in depends with either - or _.
            deps = set(filter(None, field('depends').replace('-', '_').split(',')))
            if deps - loaded:
                raise ValueError(f'{name} needs {deps - loaded}')
            imports = versions('--dump-modversions', ko)
            missing = [sym for sym, crc in imports.items() if symbols.get(sym) != crc]
            if not imports or missing:
                raise ValueError(f'{name}: unresolved imports or CRC mismatch {missing[:8]}')
            counts[name] = len(imports)
            exports = versions('--show-exports', ko)
            if symbols.keys() & exports.keys():
                raise ValueError(f'{name} duplicates an export')
            symbols.update(exports)
            loaded.add(name.replace('-', '_'))
    print(len(counts), 'early and manifest modules,', sum(counts.values()), 'matching imports')
    print('Checked candidate imports', {name: counts[name] for name in targets})
    print(len(order), 'load entries,', sum(counts[n] for n in targets), 'candidate imports')


def build(args):
    if args.out.exists() or args.out.is_symlink():
        raise FileExistsError(args.out)
    orig = checked(args.base, BASE)
    checked(args.overlay, OVERLAY)
    old = ramdisk(orig)
    profile = args.profile
    targets = PROFILES[profile]
    size, = struct.unpack_from('<I', orig, 24)
    dt_size, = struct.unpack_from('<I', orig, 2100)
    start = 4096 + align(size)
    off = start + align(dt_size)
    frag = bytearray(orig[off:off + 4096])
    dt = orig[start:start + dt_size]
    if any(orig[off+4096:]) or struct.unpack_from('>10I', dt) != (
            0xd7b7ab1e, len(dt), 32, 32, 1, 32, 2048, 0, len(dt)-64, 64):
        raise ValueError('unexpected J10 table')
    files = read_cpio(gzip.decompress(orig[4096:4096+size]))
    order = old['graphics.load'].decode().split()
    additions = {}
    for n, folder in targets.items():
        key = module(n)
        if (n in order) != (n in REPLACE) or (key in files) != (n in REPLACE):
            raise ValueError(f'unexpected overlap {n}')
        if n == 'mtk-btcvsd':
            order.insert(order.index('mt6885-mt6359p'), n)
        elif n not in REPLACE:
            order.append(n)
        additions[key] = (args.artifacts / folder / (n + '.ko')).read_bytes()
        files[key] = entry(0o100644, additions[key])
    manifest = ('\n'.join(order) + '\n').encode()
    files['graphics.load'] = (files['graphics.load'][0], manifest)
    files['TRAILER!!!'] = entry(0)
    rd = gzip.compress(write_cpio(files), compresslevel=6, mtime=0)
    with tempfile.TemporaryDirectory() as td:
        base = Path(td) / 'base.dtb'
        merged = Path(td) / 'merged.dtb'
        base.write_bytes(dt[64:])
        gps.prepare_base(base)
        sp.run(['fdtput', '-t', 's', base, '/consys@18000000', 'radio-support', 'bt', 'fm', 'gps'], check=True)
        if profile != 'radio':
            io.patch(base, ir=True, nfc='j10-nq-nci' in targets)
        blob = base.read_bytes()
        table = bytearray(dt[:64])
        struct.pack_into('>I', table, 4, len(blob)+64)
        struct.pack_into('>I', table, 32, len(blob))
        tree = bytes(table) + blob
        header = bytearray(orig[:4096])
        struct.pack_into('<I', header, 24, len(rd))
        struct.pack_into('<I', header, 2100, len(tree))
        struct.pack_into('<I', frag, 0, len(rd))
        data = bytes(header) + rd.ljust(align(len(rd)), b'\0') + tree.ljust(align(len(tree)), b'\0') + frag
        if len(data) > len(orig):
            raise ValueError('vendor_boot overflow')
        image = data.ljust(len(orig), b'\0')
        actual = ramdisk(image)
        if actual != {**old, **additions, 'graphics.load': manifest}:
            raise ValueError('ramdisk readback failed')
        pos = 4096 + align(struct.unpack_from('<I', image, 24)[0])
        length, = struct.unpack_from('<I', image, 2100)
        if image[pos:pos+length] != tree:
            raise ValueError('DT table readback failed')
        base.write_bytes(image[pos+64:pos+length])
        sp.run(['fdtoverlay', '-i', base, '-o', merged, args.overlay], check=True)
        validate_tree(merged, profile)
        audit(actual, actual['graphics.load'].decode().split(), targets, args.gki)
        result = {'vendor_boot.img': image, 'base.dtb': blob, 'merged.dtb': merged.read_bytes(),
                  'graphics.load': manifest}
    args.out.mkdir(parents=True, exist_ok=False)
    hashes = ''
    for name, payload in result.items():
        path = args.out / name
        with path.open('xb') as f:
            f.write(payload)
        digest = hashlib.sha256(payload).hexdigest()
        checked(path, digest)
        hashes += f'{digest}  {name}\n'
    (args.out / 'SHA256SUMS').write_text(hashes)
    print(profile, hashes.splitlines()[0], 'offline, boot untested')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('base', 'overlay', 'artifacts', 'gki', 'out'):
        parser.add_argument('--'+name, type=Path, required=True)
    parser.add_argument('--profile', required=True, choices=PROFILES)
    build(parser.parse_args())
