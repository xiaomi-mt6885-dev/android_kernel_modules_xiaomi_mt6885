#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Validate the merged MT6885 fixed-PD board description."""
import subprocess
import sys


def check(dt):
    def get(node, key, kind='s'):
        return subprocess.check_output(['fdtget', '-t', kind, dt, node, key], text=True).strip()

    def expect(node, key, value):
        result = get(node, key, 's' if isinstance(value, str) else 'u')
        if isinstance(value, tuple):
            result = tuple(map(int, result.split()))
        elif isinstance(value, int):
            result = int(result)
        if result != value:
            raise ValueError(f'{node} {key} returned {result!r}, expected {value!r}')

    bus = '/i2c5@11F00000'
    tcpc = bus + '/usb_type_c@4e'
    sink = tcpc + '/connector'
    pmu = bus + '/subpmic@34'
    chg = pmu + '/charger'
    if 'xiaomi,cezanne' not in get('/', 'compatible').split():
        raise ValueError('expected Cezanne')
    expect('/aliases', 'i2c5', bus)
    expect(bus, 'id', 5)
    for node in (bus, tcpc, '/tcpc_pd'):
        if get(node, 'status') not in ('ok', 'okay'):
            raise ValueError(f'{node} disabled')
    expect('/tcpc_pd', 'interrupts', (25, 2, 25, 0))
    expect(tcpc, 'compatible', 'mediatek,usb_type_c')
    expect(tcpc, 'reg', 0x4e)
    expect(sink, 'compatible', 'usb-c-connector')
    expect(sink, 'power-role', 'sink')
    expect(sink, 'data-role', 'device')
    expect(sink, 'op-sink-microwatt', 2500000)
    expect(sink, 'sink-pdos', ((1 << 26) | (5000 // 50 << 10) | 150, (9000 // 50 << 10) | 150))
    if 'source-pdos' in subprocess.check_output(['fdtget', '-p', dt, sink], text=True).split():
        raise ValueError('unexpected source PDOs')
    expect('/charger', 'pd_vbus_upper_bound', 9000000)
    expect('/charger', 'ac_charger_input_current', 1500000)
    expect('/lk_charger', 'pd_charger_current', 1500000)
    expect('/lk_charger', 'usb_charger_current', 500000)
    expect(chg, 'compatible', 'mediatek,mt6360-chg')
    expect(chg, 'xiaomi,j10-fixed-pd', ())
    expect(chg, 'richtek,vinovp-microvolt', 11000000)
    expect(chg, 'io-channel-names', 'vbus ibus temp-jc')
    adc = int(get(pmu + '/adc', 'phandle', 'u'))
    expect(chg, 'io-channels', (adc, 1, adc, 5, adc, 8))
    expect('/i2c9@11CB1000/xmusb350-charger@35', 'reg', 0x35)
    print('PASS J10 sink, IRQ, 5 V and 9 V PDOs, PMU OVP, ADC and original board limits')


if __name__ == '__main__':
    check(sys.argv[1])
