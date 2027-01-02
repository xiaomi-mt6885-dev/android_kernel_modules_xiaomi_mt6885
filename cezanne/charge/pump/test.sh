#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
dt=$(realpath "$1")
cd "$(dirname "$0")/../../.."
o=$(realpath -m "${PUMP_OUT:-../out/j10-pump}")/host
mkdir -p "$o/linux"
export TMPDIR="$o"
for h in i2c module of power_supply swab; do : > "$o/linux/$h.h"; done
bus=/i2c9@11CB1000
node=$bus/bq2597x-standalone@66
[[ " $(fdtget -t s "$dt" / compatible) " == *" xiaomi,cezanne "* ]]
[[ " $(fdtget -t s "$dt" / compatible) " == *" mediatek,mt6885 "* ]]
[[ $(fdtget -t s "$dt" /aliases i2c9) == "$bus" ]]
[[ $(fdtget -t x "$dt" "$bus" id) == 9 ]]
[[ $(fdtget -t s -d okay "$dt" "$bus" status) =~ ^ok(ay)?$ ]]
[[ $(fdtget -t s -d okay "$dt" "$node" status) =~ ^ok(ay)?$ ]]
[[ $(fdtget -t s "$dt" "$node" compatible) == ti,bq2597x-standalone ]]
[[ $(fdtget -t x "$dt" "$node" reg) == 66 ]]
[[ $(fdtget -t u "$dt" "$node" ti,bq2597x,sense-resistor-mohm) == 5 ]]
for prop in reg compatible ti,bq2597x,sense-resistor-mohm interrupts; do
    [[ $(fdtget -t bx "$dt" "$node" "$prop") == "$(fdtget -t bx ../backups/live.dtb "$node" "$prop")" ]]
done
echo 'PASS J10 I2C9 address, live stock DT, standalone mode and 5 mOhm configuration'
orig=../stock/drivers/power/supply/ti_cezanne
# Compile 4.14's own word conversion path as reference. Only BQ25968 is exercised.
{
    sed -n '/^enum {$/,/^};/p' "$orig/bq2597x_charger.c" | sed '/^};/q'
    sed -n '/^#define ADC_REG_BASE/,/^}/p' "$orig/bq2597x_charger.c"
} > "$o/stock-adc.h"
"${CC:-cc}" -Wall -Wextra -Werror -Wno-unused-parameter -O2 -std=gnu11 \
    -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$o" -Icezanne/bq2597x -I"$orig" cezanne/charge/pump/test.c -o "$o/test"
"$o/test"
