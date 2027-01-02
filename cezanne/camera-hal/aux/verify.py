#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
from subprocess import check_output
import sys
from prepare import SENSORS


def verify(dt):
    def check(node, key, expected):
        typ = 's' if isinstance(expected, str) else 'u'
        actual = check_output(['fdtget', '-t', typ, dt, node, key], text=True).strip()
        if actual != str(expected):
            raise ValueError(f'{node}.{key} = {actual}, expected {expected}')

    wires = {1: (4, 'sub', 0x1a, 131, 137), 2: (8, 'main_two', 0x78, 143, 150),
             3: (8, 'sub_two', 0x5a, 130, 136), 4: (4, 'main_three', 0x40, 144, 151)}
    for slot, name, *_ in SENSORS:
        bus, role, addr, rst, mclk = wires[slot]
        path = '/i2c4@11D02000' if bus == 4 else '/i2c8@11D04000'
        node = f'{path}/camera_{role}@{addr:x}'
        check('/kd_camera_hw1@1a004000', f'cam{slot}_enable_sensor', name+'_mipi_raw')
        check('/aliases', f'i2c{bus}', path)
        check(path, 'compatible', 'mediatek,mt6873-i2c')
        check(path, 'clock-frequency', 400000)
        check(path, 'scl-gpio-id', 139 if bus == 4 else 122)
        check(path, 'sda-gpio-id', 140 if bus == 4 else 123)
        check(node, 'reg', addr)
        check(node, 'compatible', 'mediatek,camera_' + role)
        check(node, 'status', 'okay')
        check(f'/pinctrl/cam{slot}@1/pins_cmd_dat', 'pinmux', rst << 8)
        check(f'/pinctrl/camera_pins_cam{slot}_mclk_4ma/pins_cmd_dat', 'pinmux', mclk << 8 | 1)
    print('J10 auxiliary sensor DT buses, slots, reset and clock routing PASS')


if __name__ == '__main__':
    verify(Path(sys.argv[1]))
