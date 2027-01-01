#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
driver=kernel_device_modules-6.12/drivers/power/supply
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{algo.inc,state.inc,test}; rmdir "$tmp"' EXIT
# Compile the production thresholds and interrupt handlers with a mock gauge.
awk '/^struct mtk_battery_algo \{/ { emit=1 } emit; /^}/ { emit=0 }' "$driver/mtk_battery.h" > "$tmp/state.inc"
awk '
  /^#define (UNIT_TRANS_100|CAR_MIN_GAP|DIFF_SOC_SETTING)[[:space:]]/ { print }
  /^(void|static int|static s64) (fgr_update_(quse|uisoc_threshold|uisoc_ht|uisoc_lt|c_dod|fg_bat_int1_threshold)|fgr_set_soc_by_vc_mode|fgr_bat_int(1|2|2_h|2_l)_handler|fgr_time_handler|j10_car_to_uisoc|j10_uisoc_step)\(/ { emit=1 }
  emit
  /^}/ { emit=0 }
' "$driver/mtk_battery.h" "$driver/mtk_battery_algo.c" > "$tmp/algo.inc"

"${CC:-cc}" -I"$tmp" -std=gnu11 -O2 -Wall -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all cezanne/charge/test-soc.c -o "$tmp/test"
"$tmp/test"
