#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
out=$(realpath ../../../out/j10-069/all106/accdet)
base=$(realpath ../../../out/j10-069/all105/sco-lk)
cmp accdet.h "$out/build/accdet.h"
cmp accdet-state.h "$out/build/accdet-state.h"
python3 -B - "$out" "$base" <<'PY'
from pathlib import Path
from tempfile import TemporaryDirectory
import sys, subprocess as sp
import bench_dt as dt
out, base = map(Path, sys.argv[1:])
driver = (out/'build/j10-fsa4480.c').read_text()
acc = (out/'build/accdet.h').read_text()
assert 'regmap_write' not in acc and 'regmap_update_bits' not in acc
assert driver.count('input_register_device(') == 1
assert 'cancel_delayed_work_sync(&fsa->poll)' in driver
assert 'j10_accdet_init(fsa);' in driver
(out/'host-driver.h').write_text(driver[driver.index('#define FSA_ID'):driver.index('#include "accdet.h"')] +
    acc[acc.index('#define J10_CON1'):acc.index('static struct regmap *j10_get_pmic')])
order=(out/'bench.load').read_text().splitlines()
assert all(order.index(x) < order.index('j10-fsa4480') for x in
           ['mtk-pmic-wrap', 'mt6397', 'mt635x-auxadc', 'nvmem-mt635x-efuse'])
assert order.index('j10-fsa4480') + 1 == order.index('j10-tcpm')
assert not any('accdet' in x for x in order)
with TemporaryDirectory(dir=out) as tmp:
    scratch = Path(tmp)/'mut.dtb'
    dest = Path(tmp)/'output.dtb'
    cases = [(dt.ACC,'accdet-mic-vol','u','4'), (dt.ACC,'fsa4480-i2c-handle','u','1'),
             (dt.ACC,'headset-three-key-threshold','u','0 80 80 400'),
             (dt.EFUSE,'status','s','disabled'), (dt.ADC+'/accdet','channel','u','5'),
             (dt.ADC+'/accdet','resistance-ratio','u','2 1'), (dt.FSA,'nvmem','u','4')]
    for node, prop, fmt, value in cases:
        scratch.write_bytes((base/'merged.dtb').read_bytes())
        sp.check_call(['fdtput','-t',fmt,scratch,node,prop,*value.split()])
        try:
            dt.build(scratch,dest)
        except SystemExit:
            assert not dest.exists()
        else:
            raise AssertionError(prop)
    print('PASS 7 invalid DT cases, unique input and provider load order')
PY
for cc in gcc clang; do
  "$cc" -std=gnu11 -O2 -Wall -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$out" test.c -o "$out/test-$cc"
  "$out/test-$cc"
done
(cd "$out"; sha256sum -c SHA256SUMS)
