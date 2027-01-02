#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Use exact non-NUL-terminated LK properties from saved J10 boots."""
from pathlib import Path
import subprocess

base = Path(__file__).resolve().parents[4]
dtbs = [base / 'backups/live.dtb']
# A second set of archived 4.14 and 6.18 live FDTs is optional.
for name in ('414.dtb', 'live.dtb'):
    path = base / 'out/j10-069/wifi101/device' / name
    if path.exists():
        dtbs.append(path)
for dt in dtbs:
    def prop(name):
        raw = subprocess.check_output(['fdtget', '-t', 'bx', dt, '/chosen', 'atag,' + name])
        data = bytes(int(v, 16) for v in raw.split())
        assert data
        return data

    def blob(data):
        return '(const unsigned char[]){' + ','.join(map(str, data)) + '},' + str(len(data))

    mode, volt, amp = (prop(n) for n in ('boot', 'fg_swocv_v', 'fg_swocv_i'))
    assert len(mode) == 16
    print('capture(' + ','.join((blob(mode), blob(volt), blob(amp),
                                 str(int.from_bytes(mode[8:12], 'little')), str(int(volt)),
                                 str(int(amp)))) + ');')
