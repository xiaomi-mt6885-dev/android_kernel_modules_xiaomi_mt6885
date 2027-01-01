# SPDX-License-Identifier: GPL-2.0-only
import argparse
import gzip
import hashlib
from pathlib import Path
import struct
import subprocess as sp
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'cannon'))
from cezanne_v4 import split
from pack_boot import entry, write_cpio, read_cpio, boot_parts

parser = argparse.ArgumentParser()
parser.add_argument('gki', type=Path)
parser.add_argument('out', type=Path)
parser.add_argument('backups', type=Path)
parser.add_argument('--modem', type=Path, help='Directory of tested CCCI modules to load before Android init')
parser.add_argument('--peripherals', action='store_true',
                    help='Use the J10 SPI1/VFP and camera I2C build')
parser.add_argument('--goodix', action='store_true',
                    help='Load the J10 Goodix driver with the matching ISEE module')
parser.add_argument('--fan53870', action='store_true',
                    help='Load the J10 camera regulators on I2C7')
parser.add_argument('--conn-clock', action='store_true',
                    help='Register the MT6885 SCPSYS clock for CONSYS consumers')
parser.add_argument('--btif', action='store_true',
                    help='Register the J10 BTIF transport and clock without starting the radio')
parser.add_argument('--gm30-restore', action='store_true',
                    help='Allow one read-only import of the J10 GM30 cycle history')
parser.add_argument('--gps-memory', action='store_true',
                    help='Link the MT6885 GPS node to its existing reserved memory')
parser.add_argument('--board-temp', action='store_true',
                    help='Expose the J10 board, connector and charger temperatures')
parser.add_argument('--fixed-pd', action='store_true',
                    help='Include the J10 MT6360 sink and fixed 9 V charging policy')
parser.add_argument('--torch', action='store_true', help='Load the J10 MT6360 torch driver')
parser.add_argument('--radio-core', action='store_true',
                    help='Stage wireless-regdb and load rfkill, cfg80211 and bluetooth')
parser.add_argument('--scp-supply', action='store_true',
                    help='Expose the dedicated SSHUB request for the sensor hub')
parser.add_argument('--sensor-hub', action='store_true',
                    help='Load the J10 automatic SCP owner before the vendor sensor HAL')
parser.add_argument('--imx682', action='store_true',
                    help='Bind main camera pins and VCAMIO for independent sensor testing')
parser.add_argument('--hall', action='store_true', help='Load the AKM09970 Hall sensor')
parser.add_argument('--reboot', action='store_true', help='Load the J10 fastboot notifier after the RTC')
args = parser.parse_args()
if args.board_temp and not args.modem:
    parser.error('--board-temp requires the J10 AUXADC from --modem')
if args.sensor_hub and not args.scp_supply:
    parser.error('--sensor-hub requires --scp-supply')
if args.imx682 and not args.fan53870:
    parser.error('--imx682 requires --fan53870 for the main camera supplies')
if args.fan53870 and not args.peripherals:
    parser.error('--fan53870 requires --peripherals for I2C7 and GPIO134')
if args.goodix and not args.peripherals:
    parser.error('--goodix requires --peripherals for SPI1 and VFP')
g, out, src = args.gki, args.out, args.backups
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
    'regulator_ignore_unused fw_devlink=permissive '
    'firmware_class.path=/lib/firmware,/vendor/firmware '
    'ramoops.mem_address=0x4d010000 ramoops.mem_size=0xe0000 ramoops.record_size=0x1000 '
    'ramoops.ftrace_size=0x1000 watchdog.open_timeout=0 ramoops.console_size=0x40000 ramoops.pmsg_size=0x10000')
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

# Stock reg_base_eint references APIRQ. MT6885 has 223 AP lines, 32 debounce.
cells('/pinctrl', 'mediatek,eint', 0x3f)
cells('/apirq@1000b000', 'mediatek,total-pin-number', 223)
cells('/apirq@1000b000', 'interrupt-parent', 1)
put('/apirq@1000b000', 'reg-name', 'eint')
put('/pwrap@10026000/mt6359-pmic/mt6359regulator/ldo_vsram_others',
    'regulator-compatible', 'ldo-vsram-others')
# Early Kbase is gated by verified GPU power.
put('/mali@13000000', 'status', 'okay')
# The fixed 26 MHz MFG bring-up has no OPP provider for full GED.
cells('/ged', 'xiaomi,gralloc-extra-only')
put("/dp_intf@14125000", "status", "okay")
# MT6397 supplies named IRQ resources only to its MFD children.
rtc = '/pwrap@10026000/mt6359-pmic/mt6359_rtc'
put(rtc, 'compatible', 'mediatek,mt6359p-rtc')
keys = '/pwrap@10026000/mt6359-pmic/keys'
sp.check_call(['fdtput', '-c', dt, keys, keys + '/power'])
put(keys, 'compatible', 'mediatek,mt6359p-keys')
cells(keys + '/power', 'linux,keycodes', 116)
cells(keys + '/power', 'wakeup-source')
gauge = '/pwrap@10026000/mt6359-pmic/gauge'
put('/mt6359_gauge', 'status', 'disabled')
sp.check_call(['fdtput', '-c', dt, gauge])
put(gauge, 'compatible', 'mediatek,mt6359p-gauge')
put(gauge, 'status', 'okay')
put(gauge, 'gauge_name', 'gauge')
put(gauge, 'alias_name', 'MT6359')
# MT6359P RTC exposes the high bytes of AL_HOU and AL_MTH in that order.
# The gauge keeps the user-visible percentage separate from PMIC CON0.
cells(rtc, '#address-cells', 1)
cells(rtc, '#size-cells', 1)
fg_cells = [('fg-init@0', 0x304, 'initialization'), ('fg-soc@1', 0x305, 'state-of-charge')]
for offset, (name, handle, _) in enumerate(fg_cells):
    node = rtc + '/' + name
    sp.check_call(['fdtput', '-c', dt, node])
    cells(node, 'reg', offset, 1)
    cells(node, 'phandle', handle)
cells(gauge, 'nvmem-cells', *(h for _, h, _ in fg_cells))
put(gauge, 'nvmem-cell-names', *(n for _, _, n in fg_cells))
put("/pwrap@10026000/mt6359-pmic/mt635x-auxadc", "compatible", "mediatek,mt6359p-auxadc")
aux = '/pwrap@10026000/mt6359-pmic/mt635x-auxadc'
for name, channel in [('imp', 15), ('imix_r', 16)]:
    sp.check_call(['fdtput', '-c', dt, aux + '/' + name])
    cells(aux + '/' + name, 'channel', channel)
cells(aux + '/imp', 'resistance-ratio', 7, 2)
cells(gauge, 'phandle', 0x301)
cells(gauge, 'mediatek,battery-profile', 0x1b6)
cells(gauge, 'bootmode', 0xf0)
put('/battery', 'compatible', 'mediatek,battery manager')
cells('/battery', 'gauge1', 0x301)
cells('/battery', 'bootmode', 0xf0)
cells('/battery', 'mediatek,kernel-gauge')
if args.gm30_restore:
    cells(gauge, 'xiaomi,gm30-restore')
cells('/battery', 'RBAT_PULL_UP_R', 100000)
cells('/battery', 'RBAT_PULL_UP_VOLT', 2800)
cells('/battery', 'charge-full-design-microamp-hours', 4500000)
cells(gauge, "io-channels", 0x102, 3, 0x102, 0, 0x102, 14, 0x102, 15, 0x102, 16)
put(gauge, "io-channel-names", "pmic_battery_temp", "pmic_battery_voltage", "pmic_bif_voltage", "pmic_ptim_voltage", "pmic_ptim_r")
cells('/disp_aal@14009000', 'mtk-dre30-support', 0)
put('/dp_tx@14800000', 'status', 'disabled')
# MT6885 display-only M4U. The shared Gen3 SMI tables use mt6885/smi_port.h.
common = '/smi_common@1411f000'
put(common, 'compatible', 'mediatek,mt6893-smi-common', 'mediatek,smi_common')
cells(common, 'mediatek,common-id', 0)
cells(common, 'smi-common')
put(common, 'clock-names', 'smi_pd', 'mm-comm', 'mm-gals', 'mm-infra', 'mm-iommu')
for i, larb in enumerate(['/smi_larb0@14118000', '/smi_larb1@14119000']):
    put(larb, 'compatible', 'mediatek,mt6893-smi-larb', 'mediatek,smi_larb'+str(i), 'mediatek,smi_larb')
    cells(larb, 'mediatek,smi-supply', 0x71, 0)
    put(larb, 'clock-names', 'smi_pd')
m4u = '/m4u@1411a000'
put(m4u, 'compatible', 'mediatek,mt6885-disp-iommu', 'mediatek,iommu_v0')
put(m4u, 'clock-names', 'disp-infra-ck', 'bclk', 'power')
cells(m4u, 'mediatek,larbs', 0x52, 0x53)
# The old gce@10318000 is a consumer. Only the two mailboxes own MMIO.
sp.check_call(['fdtput', '-c', dt, '/cmdq-config'])
cells('/cmdq-config', 'gce-core-num', 2)
cells('/cmdq-config', 'cmdq-first-err-disable', 0, 0)
for hwid, node in enumerate(['/gce_mbox@10228000', '/gce_mbox_m@10318000']):
    # Convert LK's u16 default_tokens. The first panel frame is already
    # owned by LK; seed STREAM_EOF once on GCE-D, never CONFIG_DIRTY.
    raw = bytes.fromhex(''.join(x.zfill(2) for x in sp.check_output(
        ['fdtget', '-t', 'bx', dt, node, 'default_tokens'], text=True).split()))
    tokens = [v[0] for v in struct.iter_unpack('>H', raw)]
    if hwid == 0:
        tokens = sorted(set(tokens + [641]))
    assert tokens and max(tokens) < 1024
    encoded = b''.join(struct.pack('>H', v) for v in tokens)
    put(node, 'default-tokens', *(format(b, 'x') for b in encoded), typ='bx')
    assert bytes(int(x,16) for x in sp.check_output(['fdtget','-t','bx',dt,node,'default-tokens']).split()) == encoded
    cells(node, 'gce-hwid', hwid)
    cells(node, 'error-irq-bug-on', 0)
for bus, path in [(0, '/i2c0@11015000'), (5, '/i2c5@11F00000'), (7, '/i2c7@11D03000'), (9, '/i2c9@11CB1000')]:
    put('/aliases', 'i2c' + str(bus), path)
    put(path, 'compatible', 'mediatek,mt6873-i2c')
    put(path, 'status', 'okay')
    cells(path, 'ch-offset-i2c', 0x100 if bus == 9 else 0)

camera_buses = {2: ('/i2c2@11D01000', 2), 4: ('/i2c4@11D02000', 3),
                8: ('/i2c8@11D04000', 5)}
if args.peripherals:
    for bus, (path, index) in camera_buses.items():
        put('/aliases', 'i2c' + str(bus), path)
        put(path, 'compatible', 'mediatek,mt6873-i2c')
        put(path, 'status', 'okay')
        cells(path, 'ch-offset-i2c', 0x100)

bus5 = '/i2c5@11F00000'
remove(bus5, 'mediatek,use-push-pull')
cells(bus5, 'mediatek,cannon-i2c-frequency', 400000)
pmu = bus5 + '/subpmic@34'
sp.check_call(['fdtput', '-c', dt, pmu])
cells(pmu, 'interrupt-parent', 2)
cells(pmu, 'interrupts', 24, 2, 24, 0)
cells(pmu, 'mediatek,ldo-regulators', 0xed)
cells(pmu, 'mediatek,pmic-regulators', 0xec)
put('/disp_leds/backlight', 'default-state', 'half')
cells('/disp_leds/backlight', 'max-hw-brightness', 2047)
touch = '/i2c0@11015000/gt9896@5d'
sp.check_call(['fdtput', '-c', dt, touch])
cells(touch, 'reset-gpios', 2, 20, 0)
cells(touch, 'irq-gpios', 2, 21, 0)
adc = pmu + '/adc'
sp.check_call(['fdtput', '-c', dt, adc])
put(adc, 'compatible', 'mediatek,mt6360-adc')
cells(adc, '#io-channel-cells', 1)
cells(adc, 'phandle', 0x302)
if args.board_temp:
    for role, name, channel in [('usb', 'ts', 10), ('charger', 'temp-jc', 8)]:
        node = f'/j10-{role}-temp'
        sp.check_call(['fdtput', '-c', dt, node])
        put(node, 'compatible', f'xiaomi,cezanne-{role}-temp')
        cells(node, 'io-channels', 0x302, channel)
        put(node, 'io-channel-names', name)
cells('/battery', 'io-channels', 0x302, 3)
put('/battery', 'io-channel-names', 'vsys')
charger = pmu + '/charger'
sp.check_call(['fdtput', '-c', dt, charger])
put(charger, 'compatible', 'mediatek,mt6360-chg')
cells(charger, 'richtek,vinovp-microvolt', 11000000 if args.fixed_pd else 6500000)
cells(charger, 'phandle', 0x303)
channels = [0x302, 1, 0x302, 5]
channel_names = ['vbus', 'ibus']
if args.fixed_pd:
    channels.extend((0x302, 8))
    channel_names.append('temp-jc')
    cells(charger, 'xiaomi,j10-fixed-pd')
    # The original overlay supplies compatible, address and status.
    tcpc = '/i2c5@11F00000/usb_type_c@4e'
    connector = tcpc + '/connector'
    sp.check_call(['fdtput', '-c', dt, tcpc])
    sp.check_call(['fdtput', '-c', dt, connector])
    put(connector, 'compatible', 'usb-c-connector')
    put(connector, 'power-role', 'sink')
    put(connector, 'data-role', 'device')
    cells(connector, 'sink-pdos', 0x04019096, 0x0002d096)
    cells(connector, 'op-sink-microwatt', 2500000)
cells(charger, 'io-channels', *channels)
put(charger, 'io-channel-names', *channel_names)
cells('/battery', 'charger', 0x303)
cells('/battery', 'power-supplies', 0x303)
# The 4.14 codec was a standalone platform device. In ACK its
# regmap comes from the MT6359P MFD, beside the calibration provider.
pmic = '/pwrap@10026000/mt6359-pmic'
codec = pmic + '/mt6359codec'
efuse = pmic + '/efuse'
sp.check_call(['fdtput', '-c', dt, codec, efuse])
put('/mt6359_snd', 'status', 'disabled')
put(efuse, 'compatible', 'mediatek,mt6359p-efuse')
cells(efuse, 'phandle', 0x311)
put(codec, 'compatible', 'mediatek,mt6359p-sound')
cells(codec, 'phandle', 0x312)
cells(codec, '#sound-dai-cells', 1)
cells(codec, 'io-channels', 0x102, 12)
put(codec, 'io-channel-names', 'pmic_hpofs_cal')
cells(codec, 'nvmem', 0x311)
put(codec, 'nvmem-names', 'pmic-hp-efuse')
put(pmic + '/mt6359regulator/ldo_vaud18', 'regulator-compatible', 'ldo-vaud18')
cells(codec, 'vaud18-supply', 0x10a)
cells('/sound', 'mediatek,audio-codec', 0x312)
# Open-drain amplifier IRQs must idle high before the I2C driver probes.
for addr, pin, handle in [(0x40, 31, 0x313), (0x41, 113, 0x314)]:
    irq = '/pinctrl/j10-amp-irq-%d' % pin
    amp = '/i2c7@11D03000/cs35l41@%x' % addr
    sp.check_call(['fdtput', '-p', '-c', dt, irq + '/pins', amp])
    cells(irq, 'phandle', handle)
    cells(irq + '/pins', 'pinmux', pin << 8)
    cells(irq + '/pins', 'input-enable')
    cells(irq + '/pins', 'bias-pull-up')
    put(amp, 'pinctrl-names', 'default')
    cells(amp, 'pinctrl-0', handle)
sram = '/audio_sram@11212000'
cells(sram, 'prefer-mode', 0)
cells(sram, 'mode-size', 0x12000, 0x18000)
cells(sram, 'block-size', 0x1000)
from wifi.dt import patch as add_consys_resources
add_consys_resources(dt)
from modem_dt import patch as add_modem_resources
add_modem_resources(dt)
# Allow J10 modules to bind. Only --modem includes them in early boot.
for md_node in ('/mddriver', '/dpmaif@10014000', '/ap_ccif0@10209000'):
    cells(md_node, 'xiaomi,cezanne-ack-modem')
if args.peripherals:
    from spi.dt import patch as add_spi, verify as verify_spi
    add_spi(dt)
    # Keep LK and host libfdt from conflating reset_active with the
    # GPIO134 unit-address node when adding the Goodix overlay.
    from camera import fan_dt
    fan_dt.prepare_base(dt)
if args.imx682:
    from imgsensor import imgsensor_dt
    imgsensor_dt.prepare_base(dt)
if args.scp_supply:
    from sensors import dt as scp_dt
    scp_dt.patch(dt)
if args.gps_memory:
    from gps import dt as gps_dt
    gps_dt.prepare_base(dt)
overlay = (src / 'dtbo.img').read_bytes()
size, offset = struct.unpack_from('>II', overlay, 32)
(out / 'overlay.dtbo').write_bytes(overlay[offset:offset+size])
merged = out / 'merged.dtb'
sp.check_call(['fdtoverlay', '-i', dt, '-o', merged, out / 'overlay.dtbo'])
if args.gps_memory:
    gps_dt.check(merged)
if args.peripherals:
    fan_dt.check(merged)
    if args.imx682:
        imgsensor_dt.check(merged)
    verify_spi(merged)
    for bus, (path, index) in camera_buses.items():
        def read_hex(prop):
            return sp.check_output(['fdtget', '-t', 'x', merged, path, prop]).split()
        assert sp.check_output(['fdtget', merged, '/aliases', 'i2c' + str(bus)]).strip().decode() == path
        assert sp.check_output(['fdtget', merged, path, 'compatible']).strip() == b'mediatek,mt6873-i2c'
        assert read_hex('clocks') == [b'ae', str(index).encode(), b'36', b'70']
        assert read_hex('ch-offset-i2c') == read_hex('ch_offset_default') == [b'100']
        assert read_hex('ch_offset_ccu') == [b'200']
        assert read_hex('clock-frequency') == [b'61a80']
assert sp.check_output(['fdtget', merged,
                        '/i2c7@11D03000/aw8697_haptic@5a', 'compatible']).strip() == b'awinic,aw8697_haptic'
for md_node in ('/mddriver', '/dpmaif@10014000', '/ap_ccif0@10209000'):
    assert not sp.check_output(['fdtget', '-t', 'x', merged, md_node, 'xiaomi,cezanne-ack-modem']).strip()
assert sp.check_output(['fdtget', '-t', 'u', merged, '/mddriver', 'mediatek,md-generation']).strip() == b'6297'
assert sp.check_output(['fdtget', '-t', 'x', merged, '/mddriver', 'power-domains']) == sp.check_output(
    ['fdtget', '-t', 'x', merged, '/j10-md1-power', 'phandle'])
assert sp.check_output(['fdtget', merged, '/mt6359_gauge', 'status']).strip() == b'disabled'
assert sp.check_output(['fdtget', merged, gauge, 'compatible']).strip() == b'mediatek,mt6359p-gauge'
assert sp.check_output(['fdtget', merged, gauge, 'nvmem-cell-names']).split() == [
    b'initialization', b'state-of-charge']
refs = sp.check_output(['fdtget', '-t', 'u', merged, gauge, 'nvmem-cells']).split()
assert len(refs) == 2 and refs[0] != refs[1]
for offset, (name, _, _) in enumerate(fg_cells):
    node = rtc + '/' + name
    assert sp.check_output(['fdtget', '-t', 'u', merged, node, 'phandle']).strip() == refs[offset]
    assert sp.check_output(['fdtget', '-t', 'u', merged, node, 'reg']).split() == [
        str(offset).encode(), b'1']
for node, value in [('/infracfg_ao@10001000', 0x36), ('/clocks/clk26m', 0x35), (p, 0x300),
                    (adc, 0x302), (charger, 0x303), (gauge, 0x301), ('/battery', 0x1b6),
                    ('/chosen', 0xf0), (aux, 0x102)]:
    assert int(sp.check_output(['fdtget', '-t', 'x', merged, node, 'phandle']), 16) == value
assert sp.check_output(['fdtget', '-t', 'x', merged, '/battery', 'charger']).strip() == b'303'
assert sp.check_output(['fdtget', merged, charger, 'compatible']).strip() == b'mediatek,mt6360-chg'
assert list(map(int, sp.check_output(['fdtget', '-t', 'u', merged, charger, 'io-channels']).split())) == channels
assert sp.check_output(['fdtget', merged, charger, 'io-channel-names'], text=True).split() == channel_names
if args.fixed_pd:
    from charge.pd import check_dt
    check_dt.check(merged)
assert sp.check_output(['fdtget', '-t', 'u', merged, '/battery', 'charge-full-design-microamp-hours']).strip() == b'4500000'
for prop in ('pmic', 'memory-region', 'vcn13-supply', 'vcn18-supply', 'vcn33_1_bt-supply',
             'vcn33_1_wifi-supply', 'vcn33_2_wifi-supply'):
    assert sp.check_output(['fdtget', '-t', 'x', merged, '/consys@18000000', prop]).strip() == sp.check_output(
        ['fdtget', '-t', 'x', dt, '/consys@18000000', prop]).strip()
assert b'firmware_class.path=/lib/firmware,/vendor/firmware' in sp.check_output(
    ['fdtget', merged, '/chosen', 'bootargs'])
for node in [u, m]:
    assert sp.check_output(['fdtget', merged, node, 'status']).strip() == b'okay'

assert sp.check_output(['fdtget', merged, '/mali@13000000', 'status']).strip() == b'okay'
assert sp.check_output(['fdtget', merged, '/ged', 'compatible']).strip() == b'mediatek,ged'
assert 'xiaomi,gralloc-extra-only' in sp.check_output(['fdtget', '-p', merged, '/ged'], text=True).split()
assert sp.check_output(['fdtget', merged, rtc, 'compatible']).strip() == b'mediatek,mt6359p-rtc'
blob = dt.read_bytes()
struct.pack_into('>I', table, 4, len(blob)+64)
struct.pack_into('>I', table, 32, len(blob))
table.extend(blob)
kernel = image + blob
entries = read_cpio(gzip.decompress(parts['ramdisk']))
# Route virtual displays through RenderEngine. The stock composer needs
# legacy MDP/ION for blits, and the J10 WDMA path has no working writeback.
prop_path = 'system/etc/ramdisk/build.prop'
prop_meta, ramdisk_props = entries[prop_path]
vds_prop = b'debug.sf.enable_hwc_vds=0'
if any(line.strip().split(b'=', 1)[0].strip() == vds_prop.split(b'=')[0]
       for line in ramdisk_props.splitlines()):
    raise ValueError('Unexpected J10 virtual display setting in stock ramdisk')
entries[prop_path] = prop_meta, ramdisk_props + b'\n' + vds_prop + b'\n'
fstabs = ['fstab.mt6885', 'fstab.mt6889', 'fstab.emmc']
for name in fstabs:
    entries[name] = entries[name][0], (src / name).read_bytes()
entries['lib'] = entry(0o040755)
wa = (Path(__file__).resolve().parents[1] / 'cannon/firmware/valhall-1691526.wa').read_bytes()
assert hashlib.sha256(wa).hexdigest() == '1a52a7f3c7c8b15e13e226d0956091621a83baafd80a3f93debb8271110e5951'
entries['lib/firmware'] = entry(0o040755)
j10_protection = {
    'cs35l41-dsp1-spk-prot.wmfw': '8a1fe187132681d95efdb3c397f80f252783a9662c9ff50b9874563956c083a7',
    'cs35l41-dsp1-spk-prot.bin': 'b0cf1e80b7105c20c4a1660a3209493f144d11d457d3cd9963c14af6818d019d',
    'RCV-cs35l41-dsp1-spk-prot.bin': '693ad5125bdaf2b5b178184fc1cfd95c8adcea241bd0c7e141a8469ce38e15b9',
}
for name, digest in j10_protection.items():
    data = (src / name).read_bytes()
    assert hashlib.sha256(data).hexdigest() == digest
    entries['lib/firmware/' + name] = entry(0o100644, data)
aw8697_firmware = (src / 'aw8697_haptic.bin').read_bytes()
assert hashlib.sha256(aw8697_firmware).hexdigest() == '4e3727631e4ff2afda76ffe7faefeff5bd97a608fe8faa25304a3954a0ebe17a'
entries['lib/firmware/aw8697_haptic.bin'] = entry(0o100644, aw8697_firmware)
rtp = (src / 'aw8697_rtp_1.bin').read_bytes()
assert hashlib.sha256(rtp).hexdigest() == '9a413b131ecf0ccfb02a837ddb33766d8604cc00da7937b79bd363b53c8d7d86'
entries['lib/firmware/aw8697_rtp_1.bin'] = entry(0o100644, rtp)
goodix = {
    'goodix_gt9896_cfg_J10.bin': '80917d59e1ee1fb05c1eb66343d5d0a933df9cb5b3817aa735653fc6bac9e75c',
    'goodix_gt9896_fw_J10.bin': '9bb8acf8767232f1bfc455dcc2b6c529c6af40d9a30c7e3edb78518f82cb2798',
}
for name, digest in goodix.items():
    data = (src / name).read_bytes()
    assert hashlib.sha256(data).hexdigest() == digest
    entries['lib/firmware/' + name] = entry(0o100644, data)
entries['lib/firmware/valhall-1691526.wa'] = entry(0o100644, wa)
entries['cezanne-init'] = entry(0o100755, (out / 'cezanne-init').read_bytes())
for name in ['lib/modules']:
    entries[name] = entry(0o040755)


def check_module(ko, loaded):
    deps = sp.check_output(['modinfo', '-F', 'depends', ko], text=True).strip()
    missing = set(filter(None, deps.split(','))) - loaded
    if missing:
        raise ValueError(f'Missing prerequisites for {ko.stem}: {missing}')
    name = sp.check_output(['modinfo', '-F', 'name', ko], text=True).strip()
    if name != ko.stem.replace('-', '_'):
        raise ValueError(f'Unexpected module name {name!r} in {ko}')


graphics = Path(__file__).with_name('graphics.load').read_bytes()
if args.torch:
    drivers = graphics.decode().splitlines()
    if drivers.count('mt6360-core') != 1:
        raise ValueError('J10 torch needs exactly one MT6360 core driver')
    pos = drivers.index('mt6360-core') + 1
    check_module(out / 'ko/j10-torch.ko', {name.replace('-', '_') for name in drivers[:pos]})
    drivers.insert(pos, 'j10-torch')
    graphics = ('\n'.join(drivers) + '\n').encode()
if args.reboot:
    rtc = b'rtc-mt6397\n'
    if graphics.splitlines().count(rtc.rstrip()) != 1:
        raise ValueError('J10 reboot needs exactly one RTC driver')
    graphics = graphics.replace(rtc, rtc + b'j10-reboot\n')
# The stock ccci_mdinit oneshot expects all three drivers before class core.
# Keep the early loader unchanged and append the dependency-checked list.
if args.peripherals:
    graphics = graphics.rstrip() + b'\nj10-spi1\n'
if args.goodix:
    graphics += b'j10-goodix\n'
if args.hall:
    graphics = graphics.rstrip() + b'\nj10-akm09970\n'
if args.fan53870:
    graphics = graphics.rstrip() + b'\ncez-fan53870\n'
if args.conn_clock:
    graphics = graphics.rstrip() + b'\nconn-clock\n'
if args.btif:
    graphics = graphics.rstrip() + b'\nj10-btif-clock\nbtif_drv\n'
if args.radio_core:
    radio = ['rfkill', 'cfg80211', 'bluetooth']
    regdb = {
        'regulatory.db': '2fb33ca0074db573e05ef7dd50bb45b63c0ff98b7e852e1105ebad536fae8e6b',
        'regulatory.db.p7s': 'c941c08f51c93e46722293b85631604c3740d86c3de0c75f79aef50d2e919179',
        'regulatory.db.LICENSE': 'aac5441a2957ad9688be622b5c3e6f73df25b6947159e45bc20752a234ad597f',
    }
    for name, digest in regdb.items():
        data = (out / 'regdb' / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f'Unexpected J10 wireless-regdb file {name}')
        entries['lib/firmware/' + name] = entry(0o100644, data)
    graphics = graphics.rstrip() + b'\n' + ('\n'.join(radio) + '\n').encode()
if args.sensor_hub:
    hub = ['hf_manager', 'j10-scp-memory', 'j10-scp-hub', 'j10-scp-core',
           'j10-nanohub', 'j10-scp-owner']
    if b'SCP auto ready' not in (out / 'ko/j10-scp-owner.ko').read_bytes():
        raise ValueError('Expected the automatic J10 SCP owner')
    graphics = graphics.rstrip() + b'\n' + ('\n'.join(hub) + '\n').encode()
if args.fixed_pd:
    if b'xiaomi,j10-fixed-pd\0' not in (out / 'ko/mt6360_charger.ko').read_bytes():
        raise ValueError('PD needs the matching MT6360 policy')
    pd_order = ['j10-tcpm', 'j10-micharge']
    drivers = graphics.decode().split()
    for name in pd_order:
        check_module(out / 'ko' / (name + '.ko'), {n.replace('-', '_') for n in drivers})
        drivers.append(name)
    graphics = ('\n'.join(drivers) + '\n').encode()
modem = []
if args.modem:
    modem = Path(__file__).with_name('modem.load').read_text().split()
    if not modem or modem[-1] != 'ccci_dpmaif':
        raise ValueError('Incomplete J10 modem load list')
    loaded = set()
    for name in modem:
        check_module(args.modem / (name + '.ko'), loaded)
        loaded.add(name.replace('-', '_'))
    graphics = graphics.rstrip() + b'\n' + ('\n'.join(modem) + '\n').encode()
if args.board_temp:
    auxadc = b'j10-auxadc\n'
    if graphics.splitlines().count(auxadc.rstrip()) != 1:
        raise ValueError('Expected one J10 AUXADC provider')
    graphics = graphics.replace(auxadc, auxadc + b'j10-board-temp\n')
# init checks the read-only MFG ready flag before Kbase.
entries['graphics.load'] = entry(0o100644, graphics)
for key in ('force_debuggable', 'adb_debug.prop', 'userdebug_plat_sepolicy.cil'):
    entries.pop(key, None)
for name in ['mtk_wdt', 'cezanne-early', 'isee', 'rpmb-mtk-core', 'ufs-mt6885', 'phy-mtk-tphy', 'mtu3'] + graphics.decode().split():
    directory = args.modem if name in modem else out / 'ko'
    entries['lib/modules/'+name+'.ko'] = entry(0o100644, (directory / (name+'.ko')).read_bytes())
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
assert actual[prop_path][1] == entries[prop_path][1]
assert actual[prop_path][1].splitlines().count(vds_prop) == 1
assert not {'force_debuggable', 'adb_debug.prop', 'userdebug_plat_sepolicy.cil'} & actual.keys()
assert list(actual).index('lib') < list(actual).index('lib/firmware') < list(actual).index('lib/firmware/aw8697_haptic.bin')
for name in fstabs + ['init', 'cezanne-init', 'graphics.load', 'lib/firmware/valhall-1691526.wa', 'lib/firmware/aw8697_haptic.bin']:
    assert actual[name][1] == entries[name][1]
for name in goodix:
    assert actual['lib/firmware/' + name][1] == entries['lib/firmware/' + name][1]
assert actual['lib/firmware/aw8697_rtp_1.bin'][1] == rtp
assert actual['lib/firmware/aw8697_haptic.bin'][1] == aw8697_firmware
order = actual['graphics.load'][1].decode().splitlines()
if args.fixed_pd:
    assert order.index('mt6360-adc') < order.index('mt6360_charger') < order.index('mt6359p-battery')
    assert order.index('mt6359p-battery') < order.index('j10-tcpm') < order.index('j10-micharge')
    for name in ['mt6360_charger', *pd_order]:
        assert order.count(name) == 1
        assert actual[f'lib/modules/{name}.ko'][1] == (out / 'ko' / f'{name}.ko').read_bytes()
    assert not set(order).intersection({'j10-tcpc', 'cez-xmusb350', 'cannon_bc12', 'cannon_tcpc'})
assert order.index('cezanne-disp-handoff') < order.index('cezanne-mm-clock')
assert len(order) == len(set(order))
if args.torch:
    assert order.index('j10-torch') == order.index('mt6360-core') + 1
    assert not modem or order.index('j10-torch') < order.index(modem[0])
    assert actual['lib/modules/j10-torch.ko'][1] == (out / 'ko/j10-torch.ko').read_bytes()
if args.reboot:
    assert order.index('j10-reboot') == order.index('rtc-mt6397') + 1
    assert actual['lib/modules/j10-reboot.ko'][1] == (out / 'ko/j10-reboot.ko').read_bytes()
if args.goodix:
    assert order.index('mtk_disp_notify') < order.index('j10-spi1') < order.index('j10-goodix')
    for name in ('isee', 'j10-goodix'):
        assert b'j10_teei_goodix_detected' in actual[f'lib/modules/{name}.ko'][1]
if args.hall:
    assert order.index('i2c-mt65xx') < order.index('j10-akm09970')
if args.fan53870:
    assert order.index('i2c-mt65xx') < order.index('gt9896') < order.index('cez-fan53870')
    assert actual['lib/modules/cez-fan53870.ko'][1] == (out / 'ko/cez-fan53870.ko').read_bytes()
if args.conn_clock:
    assert order.count('conn-clock') == 1 and order.index('mt6359p-regulator') < order.index('conn-clock')
    assert actual['lib/modules/conn-clock.ko'][1] == (out / 'ko/conn-clock.ko').read_bytes()
if args.btif:
    assert order.index('i2c-clock') < order.index('j10-btif-clock') < order.index('btif_drv')
    for name in ('j10-btif-clock', 'btif_drv'):
        assert actual[f'lib/modules/{name}.ko'][1] == (out / 'ko' / f'{name}.ko').read_bytes()
if args.radio_core:
    start = order.index(radio[0])
    assert order[start:start + len(radio)] == radio
    if args.btif:
        assert start == order.index('btif_drv') + 1
    if args.sensor_hub:
        assert start + len(radio) == order.index(hub[0])
    for name in radio:
        assert actual[f'lib/modules/{name}.ko'][1] == (out / 'ko' / f'{name}.ko').read_bytes()
    for name, digest in regdb.items():
        fields, data = actual['lib/firmware/' + name]
        assert fields[1] == 0o100644 and hashlib.sha256(data).hexdigest() == digest
if args.sensor_hub:
    start = order.index(hub[0])
    assert max(order.index('cez-mfg'), order.index('mt6359p-regulator')) < start
    assert order[start:start + len(hub)] == hub
    for name in hub:
        assert actual[f'lib/modules/{name}.ko'][1] == (out / 'ko' / f'{name}.ko').read_bytes()
if modem:
    if args.board_temp:
        assert order.count('j10-board-temp') == 1
        assert order.index('j10-board-temp') == order.index('j10-auxadc') + 1
        assert actual['lib/modules/j10-board-temp.ko'][1] == (out / 'ko/j10-board-temp.ko').read_bytes()
        assert order.index('mt6360-adc') < order.index('j10-board-temp')
    md_order = list(order)
    if args.board_temp:
        md_order.remove('j10-board-temp')
    assert md_order[-len(modem):] == modem
    assert order.index('j10-auxadc') < order.index('ccci_auxadc')
    assert order.index('md-power') < order.index('ccci_md_all')
    for name in modem:
        assert actual[f'lib/modules/{name}.ko'][1] == (args.modem / (name + '.ko')).read_bytes()
    assert sp.check_output(['fdtget', '-t', 'x', merged, '/md_auxadc', 'io-channels']).split() == [
        sp.check_output(['fdtget', '-t', 'x', merged, '/auxadc@11001000', 'phandle']).strip(), b'2']
for dep in ('mtk_system_heap', 'mtk_gpu_hal', 'mtk_gpufreq_wrapper_legacy',
            'mediatek-drm', 'mtk_gpu_qos', 'thermal_interface'):
    assert order.index(dep) < order.index('ged')
for dep in ('mt6360-core', 'mt6360-regulator', 'mt6360-adc',
            'mt635x-auxadc', 'mt6360_charger', 'mt6359p-battery'):
    assert order.index(dep) < order.index('cez-mfg')
assert all(actual[f'lib/modules/{name}.ko'][1] for name in graphics.decode().split())
assert order.index('leds-mtk') < order.index('mediatek-drm') < order.index('leds-mtk-disp')
assert sp.check_output(['fdtget', '-t', 'u', merged, '/disp_leds/backlight', 'max-brightness']).strip() == b'2047'
assert order.index('mt6397') < order.index('mtk-pmic-keys')
assert order.index('mt6397') < order.index('rtc-mt6397') < order.index('mt6359p-battery')
assert b'short power press requested' not in actual['lib/modules/mtk-pmic-keys.ko'][1]
assert sp.check_output(['fdtget', '-t', 'u', merged, keys + '/power', 'linux,keycodes']).strip() == b'116'
assert sp.check_output(['fdtget', '-t', 'u', merged, '/kp@10010000', 'mediatek,kpd-hw-init-map']).split()[:2] == [b'115', b'114']
assert order.index('kfifo_buf') < order.index('industrialio-triggered-buffer') < order.index('mt6360-adc')
battery = actual['lib/modules/mt6359p-battery.ko'][1]
assert battery == (out / 'ko/mt6359p-battery.ko').read_bytes()
if args.gm30_restore:
    assert b'xiaomi,gm30-restore\0' in battery and b'gm30_restore\0' in battery
    assert sp.check_output(['fdtget', '-t', 'x', merged, '/pwrap@10026000/mt6359-pmic/gauge',
                            'xiaomi,gm30-restore']).strip() == b''
assert b'expected MT6359 MFD parent' in battery and b'waits for PMIC parent' not in battery
# Emit both v4 components in a dedicated directory.
target = out / 'v4-current'
target.mkdir(exist_ok=True)
images = split(bytes(result))
for name, data in images.items():
    assert len(data) <= 64 << 20
    tmp = target / (name + '.tmp')
    tmp.write_bytes(data)
    assert tmp.read_bytes() == data
    tmp.replace(target / name)
    print(name, len(data), hashlib.sha256(data).hexdigest())
