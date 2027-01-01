#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{rtc.inc,test}; rmdir "$tmp"' EXIT
d=kernel_device_modules-6.12/drivers/power/supply
awk '/^static (int rtc_ui_soc_(get|set)|inline bool j10_rtc_soc_valid|bool j10_boot_soc)\(/ { emit=1 }
     emit
     /^}/ { emit=0 }' "$d/mtk_gauge.h" "$d/mt6359p-gauge.c" "$d/mtk_battery_algo.c" > "$tmp/rtc.inc"
"${CC:-cc}" -I"$tmp" -std=gnu11 -O2 -Wall -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all cezanne/charge/test-rtc.c -o "$tmp/test"
"$tmp/test"
