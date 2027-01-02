#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../../.."
o=$(realpath -m "${J10_PARENT_OUT:-../out/j10-069/all106/thermal-parent}")/host
src=cezanne/thermal/mt6315-parent
mkdir -p "$o"
export TMPDIR="$o"
sed '/^#include /d' "$src/j10-parent.h" > "$o/parent.inc"
sed -n '/^struct j10_pair {/,/^static ssize_t events_show/{ /^static ssize_t events_show/!p; }' \
  cezanne/thermal/mt6315/j10-mt6315.c > "$o/consumer.inc"
sed -n '/^static irqreturn_t mt6315_irq_handler(/,/^}/p' \
  ../stock/drivers/regulator/mt6315-regulator.c > "$o/stock.inc"
for cc in gcc clang; do
  "$cc" -I"$o" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
      -fsanitize=undefined -fno-sanitize-recover=all "$src/test.c" -o "$o/test-$cc"
  echo "$cc UBSan"
  "$o/test-$cc"
done
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
PATH="$g/toolchain/clang-r596125/bin:$PATH" python3 -B cezanne/thermal/mt6315/check.py
python3 -B - "$src/j10-parent.h" <<'PY'
import re, sys
from pathlib import Path
old = Path('../stock/include/linux/mfd/mt6315/registers.h').read_text()
new = Path(sys.argv[1]).read_text()
for tag, field in [('ENABLE', 'CON0'), ('SET', 'CON0_SET'), ('CLEAR', 'CON0_CLR'),
                   ('MASK', 'MASK_CON0'), ('STATUS', 'STATUS0')]:
    addr = re.search(r'^#define MT6315_TOP_INT_' + field + r'\s+\(MT6315_PMIC_REG_BASE\+(0x[0-9a-f]+)\)', old, re.M)
    if not addr or not re.search(r'^#define J10_' + tag + r'\s+' + addr.group(1) + r'$', new, re.M):
        raise ValueError(field)
print('PASS parent enable, SET, CLR, mask and status addresses match stock')
PY
