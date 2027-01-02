#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Extract only bounded, static 4.14 sensor mode and ABI fields."""
from pathlib import Path
import os
import re
import subprocess
import sys
from importlib.util import module_from_spec, spec_from_file_location

spec = spec_from_file_location('j10_metadata', Path(__file__).resolve().parents[1] / 'prepare.py')
shared = module_from_spec(spec)
spec.loader.exec_module(shared)

# Cezanne kd_camera_hw slot, driver, logical ID, declared mode count, preview size.
SENSORS = [
    (1, 's5k3t2sunny', 0x3143, 8, 2592, 1940),
    (2, 'ov02b1bofilm', 0x002b, 3, 1600, 1200),
    (3, 's5k5e9sunny', 0x559b, 3, 2592, 1940),
    (4, 'hi1337sunny', 0x1337, 3, 4208, 3120),
]


def fragment(text, marker, end):
    hits = list(re.finditer(marker, text, re.MULTILINE))
    if len(hits) != 1:
        raise ValueError(f'expected one occurrence of {marker}')
    start = hits[0].start()
    return text[start:text.index(end, start) + len(end)]


def metadata(root, out, slot, name, ident, count, width, height):
    sensor = root / 'src/common/v1_1' / (name + '_mipi_raw')
    base = name + 'mipiraw_Sensor'
    text = (sensor / (base + '.c')).read_text()
    prefix = f'aux{slot}_'
    path = out / name
    path.mkdir(exist_ok=True)
    parts = [shared.exposure_step(text), '#define LOG_INF(...)', '#define per_frame 1', '#define ENABLE_PDAF 0',
             fragment(text, r'^static struct imgsensor_info_struct imgsensor_info =', '\n};'),
             fragment(text, r'^static struct SENSOR_WINSIZE_INFO_STRUCT imgsensor_winsize_info\[', '\n};'),
             fragment(text, r'^static kal_uint32\s+get_resolution\(', '\n}'),
             fragment(text, r'^static kal_uint32\s+get_info\(', '\n}')]
    (path / 'stock-mode.h').write_text('\n'.join(parts))
    # Use exactly the same native ABI and 20-scenario GETINFO2 packing as MAIN.
    template = (Path(__file__).resolve().parent.parent / 'metadata.c').read_text()
    template = template.replace('imx682sunnymipiraw_Sensor.h', base + '.h')
    template = template.replace('0x0682', hex(ident)).replace('IMX682SUNNY', name.upper())
    template = template.replace('imx682sunny', name)
    template = template.replace('mode_num == 9', f'mode_num == {count}')
    template = template.replace('ModeNum == 9', f'ModeNum == {count}')
    template = template.replace('i < 9;', f'i < {count};')
    template = template.replace('4624', str(width)).replace('3472', str(height))
    template = re.sub(r'^\s*assert\((?:info.SensorMIPILaneNumber|res.SensorCustom4Width).*?;\s*$',
                      '', template, flags=re.MULTILINE)
    if count == 3:
        template = template.replace(', &s->hs_video, &s->slim_video','')
        template = template.replace('&s->custom1, &s->custom2, &s->custom3, &s->custom4,','')
    else:
        template = template.replace(', &s->custom4','')
    (path / 'extract.c').write_text(template)
    subprocess.run([os.getenv('HOSTCC', 'cc'), '-std=gnu11', '-O2', '-Wall', '-Werror',
                    '-I'+str(root/'inc'), '-isystem', str(sensor), '-I'+str(path), '-D_XIAOMI_CEZANNE_',
                    path/'extract.c', '-o', path/'extract'], check=True)
    raw = subprocess.check_output([path/'extract'], text=True)
    raw = raw.replace('j10_info', prefix+'info').replace('j10_resolution', prefix+'res')
    raw = raw.replace('j10_modes', prefix+'modes').replace('j10_ae', prefix+'ae')
    raw = re.sub(r'^#define J10_.*$', '', raw, flags=re.MULTILINE)
    print(f'slot {slot}: {name} {ident:04x}, {count} modes, 24 MHz, preview {width}x{height}')
    return raw


if __name__ == '__main__':
    root, out = map(Path, sys.argv[1:])
    data = ''.join(metadata(root, out, *args) for args in SENSORS)
    data += '\nstatic const struct aux_info aux_table[] = {\n'
    for slot, name, ident, count, width, height in SENSORS:
        data += (f'\t[{slot}] = {{ 0x{ident:04x}, "{name}_mipi_raw", '
                 f'aux{slot}_info, aux{slot}_res, &aux{slot}_ae, aux{slot}_modes, ARRAY_SIZE(aux{slot}_modes) }},\n')
    (out/'aux-data.h').write_text(data+'};\n')
