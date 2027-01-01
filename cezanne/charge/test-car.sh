#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
driver=kernel_device_modules-6.12/drivers/power/supply
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{gauge.inc,cycle.inc,boot.inc,test}; rmdir "$tmp"' EXIT
# Replay the actual CAR accessors and cycle callbacks.
awk '
  /^#define (PMIC_FG_(SW_READ_PRE|SW_CLEAR|LATCHDATA_ST|N?CAR_15_00|N?CAR_31_16)_(ADDR|MASK|SHIFT)|UNIT_CHARGE|DEFAULT_R_FG)[[:space:]]/ { print }
  /^static int (pre_gauge_update|post_gauge_update|j10_decode_car|j10_read_ncar|coulomb_get)\(/ { emit=1 }
  emit
  /^}/ { emit=0 }
' "$driver/../../../include/linux/mfd/mt6359p/registers.h" "$driver/mt6359p-gauge.c" > "$tmp/gauge.inc"
awk '
  /^(static void j10_cycle_car_sample|void fg_sw_bat_cycle_accu|static int reset_set)\(/ { emit=1 }
  emit
  /^}/ { emit=0 }
' "$driver/mtk_battery_daemon.c" "$driver/mtk_battery.c" > "$tmp/cycle.inc"
awk '
  /^int mtk_battery_daemon_init\(/ { init=1 }
  init && /if \(hw_version >= GAUGE_HW_V2000\) \{/ { emit=1 }
  emit && /devm_request_threaded_irq/ { print "\t}"; exit }
  emit
' "$driver/mtk_battery_daemon.c" > "$tmp/boot.inc"

"${CC:-cc}" -I"$tmp" -std=gnu11 -O2 -Wall -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all cezanne/charge/test-car.c -o "$tmp/test"
"$tmp/test"
