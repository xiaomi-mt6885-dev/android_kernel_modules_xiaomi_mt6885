#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
dt=${BQ_DTB:-../out/v4-068/merged.dtb}
o=$(realpath -m "${BQ_OUT:-../out/bq068}")
bus=/i2c9@11CB1000
node="$bus/bq2597x-standalone@66"
[[ " $(fdtget -t s "$dt" / compatible) " == *" xiaomi,cezanne "* ]]
[[ $(fdtget -t s "$dt" /aliases i2c9) == "$bus" ]]
[[ $(fdtget -t x "$dt" "$bus" id) == 9 ]]
[[ $(fdtget -t s "$dt" "$bus" status) =~ ^ok(ay)?$ ]]
[[ $(fdtget -t s "$dt" "$node" compatible) == ti,bq2597x-standalone ]]
[[ $(fdtget -t x "$dt" "$node" reg) == 66 ]]
[[ $(fdtget -t s -d okay "$dt" "$node" status) =~ ^ok(ay)?$ ]]
echo "PASS board, I2C bus, address, compatible and status"
mkdir -p "$o/mock/linux"
for file in i2c module of; do : > "$o/mock/linux/$file.h"; done
cc -std=gnu11 -Wall -Werror -O2 -I"$o/mock" -I"$o/build" cezanne/bq2597x/test.c -o "$o/mock/test"
"$o/mock/test"
