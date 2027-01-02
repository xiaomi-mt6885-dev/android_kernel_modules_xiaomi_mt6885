#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../../.."
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${J10_MT6315_OUT:-../out/j10-069/all106/thermal}")/host
src=cezanne/thermal/mt6315
mkdir -p "$o"
export TMPDIR="$o"
sed '/^#include /d' "$src/j10-mt6315.c" > "$o/driver.inc"
sed -n '/^static irqreturn_t mt6315_[67]_temp_[lh]_int_handler(/,/^}/p' \
  ../stock/drivers/misc/mediatek/thermal/mt6885/src/mtk_ti_6315.c > "$o/stock.inc"
for cc in gcc clang; do
    "$cc" -I"$o" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
      -fsanitize=undefined -fno-sanitize-recover=all "$src/test.c" -o "$o/test-${cc##*/}"
    echo "$cc UBSan"
    "$o/test-${cc##*/}"
done
PATH="$g/toolchain/clang-r596125/bin:$PATH" python3 -B "$src/check.py"
