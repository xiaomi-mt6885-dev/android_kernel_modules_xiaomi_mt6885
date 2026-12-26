# SPDX-License-Identifier: GPL-2.0-only
import gzip
import hashlib
from pathlib import Path
import struct
import subprocess as sp
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'cannon'))
from pack_boot import entry, write_cpio, read_cpio, boot_parts

g, out, src = map(Path, sys.argv[1:])
stock = (src / 'official.img').read_bytes()
info, parts = boot_parts(stock)
assert info['header_version'] == 2 and info['page_size'] == 2048
assert not info['second_size'] and not struct.unpack_from('<I', stock, 1632)[0]
image = (g / 'dl/Image.gz').read_bytes()
assert hashlib.sha256(image).hexdigest() == 'dd647ac31ce647ce98a3a2f7fc53635a4dff20e9a179f3065b6fdd18f27de53c'
dt = out / 'cezanne.dtb'
table = bytearray(parts['dtb'][:64])
assert struct.unpack_from('>II', table, 16) == (1, 32)
dt.write_bytes(parts['dtb'][64:])


def put(node, prop, *values, typ='s'):
    sp.check_call(['fdtput', '-t', typ, dt, node, prop, *values])


def cells(node, prop, *values):
    put(node, prop, *(format(v, 'x') for v in values), typ='x')


def remove(node, props):
    names = sp.check_output(['fdtget', '-p', dt, node], text=True).split()
    for prop in props.split():
        if prop in names:
            sp.check_call(['fdtput', '-d', dt, node, prop])


put('/', 'compatible', 'xiaomi,cezanne', 'mediatek,mt6885', 'mediatek,MT6885')
put('/chosen', 'bootargs', 'console=tty0 root=/dev/ram loglevel=7 log_buf_len=4M '
    'printk.devkmsg=on panic=10 clk_ignore_unused pd_ignore_unused '
    'regulator_ignore_unused fw_devlink=permissive firmware_class.path=/vendor/firmware '
    'ramoops.mem_address=0x4d010000 ramoops.mem_size=0xe0000 ramoops.record_size=0x1000 '
    'ramoops.ftrace_size=0x1000 watchdog.open_timeout=150 ramoops.console_size=0x40000 ramoops.pmsg_size=0x10000')
put('/toprgu@10007000', 'compatible', 'mediatek,mt6885-wdt', 'mediatek,mt6589-wdt')
u = '/ufshci@11270000'
put(u, 'compatible', 'mediatek,mt6885-ufshci', 'mediatek,ufshci')
put(u, 'status', 'okay')
cells(u, 'mediatek,infracfg', 0x36)
remove(u, 'clocks clock-names freq-table-hz vcc-supply mediatek,rpm-enable')
m = '/mtu3_0@11200000'
put(m, 'compatible', 'xiaomi,cezanne-mtu3', 'mediatek,mtu3')
put(m, 'status', 'okay')
cells(m, 'reg', 0, 0x11201000, 0, 0x2e00, 0, 0x11203e00, 0, 0x100)
put(m, 'reg-names', 'mac', 'ippc')
put(m, 'dr_mode', 'peripheral')
put(m, 'xiaomi,udc-name', 'musb-hdrc')
put(m, 'maximum-speed', 'high-speed')
cells(m, 'mediatek,u3p-dis-msk', 1)
remove(m, 'clocks clock-names extcon phy-cells')
cells(m, 'phys', 0x300, 3)
put(m, 'phy-names', 'port0_phy')
for node in ('/usb_xhci@11200000', '/usb3@11200000', '/usb3_phy', '/usb0phy@11e40000'):
    put(node, 'status', 'disabled')
p = '/cezanne-tphy'
sp.check_call(['fdtput', '-c', dt, p])
put(p, 'compatible', 'xiaomi,cezanne-tphy', 'mediatek,generic-tphy-v2')
cells(p, '#address-cells', 2)
cells(p, '#size-cells', 2)
cells(p, 'ranges')
p += '/usb-phy@11e40000'
sp.check_call(['fdtput', '-c', dt, p])
cells(p, 'reg', 0, 0x11e40000, 0, 0x700)
cells(p, '#phy-cells', 1)
cells(p, 'phandle', 0x300)
cells(p, 'clocks', 0x35)
put(p, 'clock-names', 'ref')
for key, v in [('eye-vrt', 3), ('eye-term', 3), ('pre-emphasis', 2), ('intr', 30), ('discth', 7)]:
    cells(p, 'mediatek,' + key, v)

overlay = (src / 'dtbo.img').read_bytes()
size, offset = struct.unpack_from('>II', overlay, 32)
(out / 'overlay.dtbo').write_bytes(overlay[offset:offset+size])
merged = out / 'merged.dtb'
sp.check_call(['fdtoverlay', '-i', dt, '-o', merged, out / 'overlay.dtbo'])
for node, value in [('/infracfg_ao@10001000', 0x36), ('/clocks/clk26m', 0x35), (p, 0x300)]:
    assert int(sp.check_output(['fdtget', '-t', 'x', merged, node, 'phandle']), 16) == value
for node in [u, m]:
    assert sp.check_output(['fdtget', merged, node, 'status']).strip() == b'okay'

blob = dt.read_bytes()
struct.pack_into('>I', table, 4, len(blob)+64)
struct.pack_into('>I', table, 32, len(blob))
table.extend(blob)
kernel = image + blob
entries = read_cpio(gzip.decompress(parts['ramdisk']))
fstabs = ['fstab.mt6885', 'fstab.mt6889', 'fstab.emmc']
for name in fstabs:
    entries[name] = entries[name][0], (src / name).read_bytes()
entries['cezanne-init'] = entry(0o100755, (out / 'cezanne-init').read_bytes())
for name in ['lib', 'lib/modules']:
    entries[name] = entry(0o040755)
for name in ['mtk_wdt', 'cezanne-early', 'isee', 'rpmb-mtk-core', 'ufs-mt6885', 'phy-mtk-tphy', 'mtu3']:
    entries['lib/modules/'+name+'.ko'] = entry(0o100644, (out / 'ko' / (name+'.ko')).read_bytes())
for name, major, minor in [('kmsg', 1, 11), ('null', 1, 3), ('console', 5, 1)]:
    f, data = entry(0o020600)
    f[9:11] = [major, minor]
    entries['dev/'+name] = f, data
entries['TRAILER!!!'] = entry(0)
ram = gzip.compress(write_cpio(entries), mtime=0)
hdr = bytearray(stock[:2048])
cmd = (info['cmdline'] + ' rdinit=/cezanne-init').encode()
assert len(cmd) < 512
hdr[64:576] = cmd.ljust(512, b'\0')
for pos, data in [(8, kernel), (16, ram), (1648, table)]:
    struct.pack_into('<I', hdr, pos, len(data))
digest = hashlib.sha1()
result = hdr.copy()
for data in [kernel, ram, b'', b'', table]:
    digest.update(data)
    digest.update(struct.pack('<I', len(data)))
    result.extend(data)
    result.extend(bytes(-len(result) % 2048))
result[576:608] = digest.digest() + bytes(12)
assert len(result) <= 64 << 20
result.extend(bytes((64 << 20) - len(result)))
check, packed = boot_parts(bytes(result))
assert packed['kernel'] == kernel and packed['dtb'][64:] == blob
actual = read_cpio(gzip.decompress(packed['ramdisk']))
for name in fstabs + ['init', 'cezanne-init']:
    assert actual[name][1] == entries[name][1]
(out / 'test003.img').write_bytes(result)
print(check)
