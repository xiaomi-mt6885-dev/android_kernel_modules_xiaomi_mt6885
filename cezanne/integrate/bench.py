#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Collect individual bench experiments with documentation, without a loader."""
import hashlib
from pathlib import Path
import sys
import zipfile

root = Path(__file__).resolve().parents[1]
a = Path(sys.argv[1])
out = a / 'bench-only.zip'
groups = {
    'camera/af': ('camera/af', ['j10-af']),
    'camera/stream': ('imgsensor/stream', ['j10-imx682-stream']),
    'camera/motor': ('motor', ['j10-drv8846']),
    'camera/control': ('multimedia', ['j10-vcu-ipi']),
    'camera/gates': ('multimedia', ['j10-media-gates']),
    'camera/vpu': ('multimedia', ['j10-vpu-dir']),
    'camera/jpeg': ('multimedia', ['mtk-jpeg-dec-hw', 'mtk-jpeg-enc-hw', 'mtk_jpeg']),
    'pm': ('pm', ['j10-cpufreq-status', 'j10-mcupm-status', 'j10-mcupm-v1']),
    'pm/lvts': ('thermal', ['j10-lvts']),
    'pm/mmopp': ('pm/mmopp', ['j10-mmopp']),
    'pump': ('charge/pump', ['j10-bq25968']),
    'fgd': ('charge/fgd', ['j10-fgd']),
}
files = {'README.md': (root/'TEST105.md').read_bytes()}
for folder, (doc, drivers) in groups.items():
    files[folder+'/README.md'] = (root/doc/'README.md').read_bytes()
    for name in drivers:
        path = folder+'/'+name+'.ko'
        data = (a/path).read_bytes()
        if data[:4] != b'\x7fELF' or data[18:20] != b'\xb7\x00':
            raise ValueError(path)
        files[path] = data
files['SHA256SUMS'] = ''.join(f'{hashlib.sha256(data).hexdigest()}  {path}\n'
                              for path, data in sorted(files.items())).encode()
with zipfile.ZipFile(out, 'x') as z:
    for name, data in sorted(files.items()):
        z.writestr(zipfile.ZipInfo(name), data, compress_type=zipfile.ZIP_DEFLATED)
with zipfile.ZipFile(out) as z:
    if z.testzip() or {n:z.read(n) for n in z.namelist()} != files:
        raise ValueError('archive readback mismatch')
print('Verified', sum(k.endswith('.ko') for k in files), 'bench modules')
