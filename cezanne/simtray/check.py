#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check 4.14 switch wiring against the actual merged J10 DT."""
from pathlib import Path
import re
import subprocess
import sys

root = Path(__file__).resolve().parents[3]
stock = root / 'stock'
dt = Path(sys.argv[1])


def get(path, name, kind='u'):
    return subprocess.check_output(['fdtget', '-t', kind, dt, path, name],
                                   text=True).strip()


def cells(path, name):
    return list(map(int, get(path, name).split()))


def verify():
    cfg = stock / 'arch/arm64/configs/cezanne_user_defconfig'
    assert 'CONFIG_SIMTRAY_STATUS=y' in cfg.read_text().splitlines()
    drv = (stock / 'drivers/misc/simtray.c').read_text()
    assert 'DEVICE_ATTR(status, 0444,' in drv and 'gpio_get_value(' in drv
    dts = stock / 'arch/arm64/boot/dts/mediatek/cezanne-mt6889.dtsi'
    assert re.search(r'status-gpio\s*=\s*<&pio 43 0>;', dts.read_text())
    dws = (stock / 'drivers/misc/mediatek/dws/mt6885/cezanne.dws').read_text()
    pin = dws.split('<gpio43>')[1].split('</gpio43>')[0]
    assert '<def_dir>IN</def_dir>' in pin and '<def_mode>1</def_mode>' in pin
    assert '<varName0>GPIO_SIM1_HOT_PLUG</varName0>' in pin
    assert '<srcPin ref_gpio="GPIO43">INT_SIM1_MODE1</srcPin>' in dws

    assert {'xiaomi,cezanne', 'mediatek,mt6885'} <= set(get('/', 'compatible', 's').split())
    assert get('/pinctrl', 'compatible', 's') == 'mediatek,mt6885-pinctrl'
    assert cells('/pinctrl', '#gpio-cells') == [2]
    pio, = cells('/pinctrl', 'phandle')
    assert pio
    tray = '/odm/simtray'
    assert get(tray, 'compatible', 's') == 'xiaomi,simtray-status'
    assert cells(tray, 'status-gpio') == [pio, 43, 0]
    assert cells('/gpio_usage_mapping', 'GPIO_SIM1_HOT_PLUG') == [pio, 43, 0]
    row = cells('/gpio@10005000', 'gpio_init_default')[7 * 43:7 * 44]
    assert row == [43, 1, 0, 0, 1, 1, 1], row
    for node in (tray, '/odm', '/pinctrl'):
        names = subprocess.check_output(['fdtget', '-p', dt, node], text=True).split()
        if 'status' in names:
            assert get(node, 'status', 's') in ('ok', 'okay')
        if node == tray:
            assert not any(n.startswith(('interrupt', 'pinctrl-')) for n in names)
    # No alternate consumer may claim the shared line or request its pinmux.
    dts = subprocess.check_output(['dtc', '-q', '-I', 'dtb', '-O', 'dts', dt], text=True)
    uses = []
    for name, payload in re.findall(r'^\s*([\w,.-]+) = <([^>]+)>;', dts, re.M):
        if 'gpio' not in name.lower() and name != 'pinmux':
            continue
        values = [int(v, 0) for v in payload.split()]
        if name == 'pinmux':
            assert not any(v >> 8 == 43 for v in values), values
        elif name != 'gpio_init_default':
            if any(a == pio and b == 43 for a, b in zip(values, values[1:])):
                uses.append(name)
    assert sorted(uses) == ['GPIO_SIM1_HOT_PLUG', 'status-gpio'], uses
    print("PASS 4.14 and DT SIM tray on GPIO43, shared input mode 1, no other pinmux", dt)


if __name__ == '__main__':
    verify()
