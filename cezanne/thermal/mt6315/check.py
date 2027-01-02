#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Confirm the two SPMI IRQ parents and 105 resource owners offline."""
import gzip
import hashlib
from pathlib import Path
import re
import struct
import subprocess as sp

root = Path(__file__).resolve().parents[4]
prev = root / 'out/j10-069/all105'
vendor = root / 'modules/kernel_device_modules-6.12/drivers'
old = root / 'stock'
thermal = '/mt6315_them_intr'


def require(ok, what):
    if not ok:
        raise ValueError(what)


def get(dt, node, prop, fmt='x'):
    return sp.check_output(['fdtget', '-t' + fmt, dt, node, prop], text=True).strip()


def check_dt(dt):
    names = []
    spec = []
    require(get(dt, thermal, 'compatible', 's') == 'mediatek,mt6315_therm_intr', thermal)
    for n, parent in ((6, '1'), (7, 'a7')):
        bus = f'/spmi@10027000/mt6315@{n}'
        reg = f'{bus}/mt6315_{n}_regulator'
        require(get(dt, bus, 'reg') == f'{n} 0 b 1', bus)
        require('mediatek,mt6315' in get(dt, bus, 'compatible', 's').split(), bus)
        require(get(dt, reg, 'compatible', 's') == f'mediatek,mt6315_{n}-regulator', reg)
        require(get(dt, reg, '#interrupt-cells') == '2', reg)
        require(get(dt, reg, 'interrupts') == f'{parent} 4 {parent} 0', reg)
        require(get(dt, reg, 'interrupt-parent') == get(dt, '/pinctrl', 'phandle'), reg)
        phandle = get(dt, reg, 'phandle')
        for name, irq, flag in [('temp_l', 4, 1), ('temp_h', 5, 1), ('rcs0', 6, 4)]:
            names.append(f'6315_{n}_{name}')
            spec.append(f'{phandle} {irq} {flag}')
    require(get(dt, thermal, 'interrupt-names', 's') == ' '.join(names), names)
    require(get(dt, thermal, 'interrupts-extended') == ' '.join(spec), spec)
    print('PASS', dt, 'S6/S7 IRQ providers and names, EINT 1/167, hwirq 4/5, RCS0 excluded')


check_dt(root / 'backups/live.dtb')
check_dt(prev / 'sco-lk/merged.dtb')
header = (old / 'include/linux/mfd/mt6315/registers.h').read_text()
for reg, addr in [('SWCID_H', 'b'), ('TOP_INT_CON0', '187'), ('TOP_INT_MASK_CON0', '18a'),
                  ('TOP_INT_STATUS0', '18d'), ('TOP_INT_RAW_STATUS0', '18e')]:
    require(re.search(r'^#define MT6315_' + reg + r'\s+\(MT6315_PMIC_REG_BASE\+0x' + addr + r'\)',
                      header, re.M), reg)
for irq, bit in [('BACK_110D', 4), ('OVER_125D', 5)]:
    for field in ['EN', 'MASK', 'STATUS', 'RAW_STATUS']:
        name = f'MT6315_PMIC_RG_INT_{field}_TEMP_{irq}_SHIFT'
        require(re.search(r'^#define ' + name + r'\s+' + str(bit) + '$', header, re.M), name)
print('PASS Stock PMIC register addresses and thermal field shifts')
b = (prev / 'sco-lk/vendor_boot.img').read_bytes()
require(hashlib.sha256(b).hexdigest() ==
        '0de76a0a739c86f36255b876f1b88ca8b32a42773f658c91b6cdd8a331e1cfed', 'wrong 105 image')
size = struct.unpack_from('<I', b, 24)[0]
ramdisk = gzip.decompress(b[4096:4096 + size])
for module in ['mtk-spmi-pmic', 'mt6315-regulator']:
    ko = root / 'out/ko' / (module + '.ko')
    img = sp.check_output(['cpio', '-i', '--quiet', '--to-stdout', 'lib/modules/' + ko.name],
                          input=ramdisk)
    require(img and img == ko.read_bytes(), module)
    imports = sp.check_output(['llvm-nm', '-u', ko], text=True)
    if module == 'mt6315-regulator':
        require('irq' not in imports and 'devm_regulator_register' in imports, imports)
    print('PASS 105 packaged', module, hashlib.sha256(img).hexdigest())
core = (vendor / 'mfd/mtk-spmi-pmic.c').read_text()
require(re.search(r'"mediatek,mt6315",\s*\.data = &common_data', core) and
        re.search(r'common_data = \{\s*\.num_pmic_irqs = 0,\s*\};', core) and
        'if (chip_data->num_pmic_irqs)' in core, 'check PMIC IRQ provider again')
links = (prev / 'device/lk/links105.txt').read_text()
for n in (6, 7):
    for bus, dev, driver in [('spmi', f'0-0{n}', 'mtk-spmi-pmic'),
                             ('platform', f'10027000.spmi:mt6315@{n}:mt6315_{n}_regulator',
                              'mt6315-regulator')]:
        require(re.search(rf' /sys/bus/{bus}/devices/{dev}/driver -> .*/drivers/{driver}$',
                          links, re.M), dev)
require('/devices/mt6315_them_intr/of_node -> ' in links and
        '/devices/mt6315_them_intr/driver -> ' not in links and
        links.rstrip().endswith('END'), '105 consumer snapshot')
print('PASS 105 PMIC and regulator ownership, no regulator IRQ implementation, thermal unbound')
