#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
dt=${BQ_DTB:-../out/j10-069/all105/sco-lk/merged.dtb}
o=$(realpath -m "${BQ_OUT:-../out/j10-069/all106/bq}")
bus=/i2c9@11CB1000
node="$bus/bq2597x-standalone@66"
[[ " $(fdtget -t s "$dt" / compatible) " == *" xiaomi,cezanne "* ]]
[[ $(fdtget -t s "$dt" /aliases i2c9) == "$bus" ]]
[[ $(fdtget -t x "$dt" "$bus" id) == 9 ]]
[[ $(fdtget -t s "$dt" "$bus" status) =~ ^ok(ay)?$ ]]
[[ $(fdtget -t s "$dt" "$node" compatible) == ti,bq2597x-standalone ]]
[[ $(fdtget -t x "$dt" "$node" reg) == 66 ]]
[[ $(fdtget -t s -d okay "$dt" "$node" status) =~ ^ok(ay)?$ ]]
[[ $(fdtget -t u "$dt" "$node" ti,bq2597x,sense-resistor-mohm) == 5 ]]
echo "PASS board, I2C bus, address, compatible, status and 5 mOhm shunt"
for src in j10-bq2597x.c sample.h telemetry.h; do
    cmp "cezanne/bq2597x/$src" "$o/build/$src"
done
mkdir -p "$o/mock/linux"
export TMPDIR="$o/mock"
for file in i2c module of swab; do : > "$o/mock/linux/$file.h"; done
orig=${CEZ_STOCK:-../stock}/drivers/power/supply/ti_cezanne/bq2597x_charger.c
{
    sed -n '/^enum {$/,/^};/p' "$orig" | sed '/^};/q'
    sed -n '/^#define ADC_REG_BASE/,/^}/p' "$orig"
} > "$o/mock/stock-adc.h"
for cc in gcc "${CLANG:-clang}"; do
    "$cc" --version | head -n1
    "$cc" -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -O2 \
        -fsanitize=undefined -fno-sanitize-recover=all -I"$o/mock" -I"$o/build" \
        cezanne/bq2597x/test.c -o "$o/mock/test-${cc##*/}"
    "$o/mock/test-${cc##*/}"
done
