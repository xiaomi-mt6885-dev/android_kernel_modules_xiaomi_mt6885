#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
driver=kernel_device_modules-6.12/drivers/power/supply/mt6360_charger.c
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{driver.inc,test}; rmdir "$tmp"' EXIT
# Compile the real register accessors, core detection state machine and PM callbacks.
awk '
  /^#define MT6360_PMU_CHG_CTRL1[[:space:]]/ { emit=1 }
  /^static int mt6360_charger_property_is_writeable/ { emit=0 }
  /^static int mt6360_usb_type\(/ { emit=1 }
  /^static void mt6360_chrdet_work\(/ { emit=0 }
  /^static u32 mt6360_vinovp_trans_to_sel\(/ { emit=1 }
  /^static DEFINE_SIMPLE_DEV_PM_OPS/ { emit=0 }
  emit
' "$driver" > "$tmp/driver.inc"
awk '/^static int j10_battery_status\(/ { emit=1 }
     /^static int bs_psy_get_property\(/ { emit=0 }
     emit' "${driver%/*}/mtk-battery-manager.c" >> "$tmp/driver.inc"
"${CC:-cc}" -I"$tmp" -std=gnu11 -O2 -Wall -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all cezanne/charge/test.c -o "$tmp/test"
"$tmp/test"
if [[ $# -gt 0 ]]; then
	dt=$1
	pmu=/i2c5@11F00000/subpmic@34
	bus=/i2c9@11CB1000
	xm=$bus/xmusb350-charger@35
	[[ " $(fdtget "$dt" / compatible) " == *" xiaomi,cezanne "* ]]
	[[ $(fdtget "$dt" "$pmu/charger" compatible) == mediatek,mt6360-chg ]]
	if fdtget -p "$dt" "$pmu/charger" | grep -Fx 'xiaomi,j10-fixed-pd' >/dev/null; then
		python3 -B cezanne/charge/pd/check_dt.py "$dt"
	else
		[[ $(fdtget -t i "$dt" "$pmu/charger" richtek,vinovp-microvolt) == 6500000 ]]
		[[ $(fdtget "$dt" "$pmu/charger" io-channel-names) == "vbus ibus" ]]
		adc=$(fdtget -t x "$dt" "$pmu/adc" phandle)
		[[ $(fdtget -t x "$dt" "$pmu/charger" io-channels) == "$adc 1 $adc 5" ]]
	fi
	[[ $(fdtget "$dt" "$pmu/adc" compatible) == mediatek,mt6360-adc ]]
	[[ $(fdtget -t s "$dt" /aliases i2c9) == "$bus" ]]
	[[ $(fdtget -t x "$dt" "$bus" id) == 9 ]]
	[[ $(fdtget -t s "$dt" "$bus" status) =~ ^ok(ay)?$ ]]
	[[ $(fdtget "$dt" "$xm" compatible) == xm,xmusb350-charger ]]
	[[ $(fdtget -t x "$dt" "$xm" reg) == 35 ]]
	[[ $(fdtget -d okay "$dt" "$xm" status) =~ ^ok(ay)?$ ]]
	echo "PASS merged J10 DT, VBUS ADC, OVP and XMUSB350 wiring"
fi
