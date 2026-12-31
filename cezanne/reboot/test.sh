#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
o=$(realpath -m "${REBOOT_OUT:-../out/j10-069/reboot076}")
if [[ ${1:-} == --target-only ]]; then
    dtb=${2:?Supply a merged J10 DTB}
    trees=("$dtb")
else
    backups=${BACKUPS:-../backups}
    dtb=${1:-../out/j10-069/combo074/merged.dtb}
    trees=("$backups/live.dtb" "$dtb")
fi
v=kernel_device_modules-6.12/include/linux/mfd
rtc=/pwrap@10026000/mt6359-pmic/mt6359_rtc
misc=/pwrap@10026000/mt6359-pmic/mt6359_misc
mkdir -p "$o/host/linux/mfd/"{mt6359p,mt6397}
export TMPDIR="$o/host"
if [[ ${1:-} != --target-only ]]; then
    gzip -dc "$backups/config.gz" > "$o/host/stock.config"
    for sym in MTK_WATCHDOG MTK_WATCHDOG_COMMON_V2 MTK_RTC RTC_DRV_MT6358 MT6358_MISC MTK_PMIC_CHIP_MT6359P; do
        grep -qx "CONFIG_$sym=y" "$o/host/stock.config"
    done
    if grep -q '^CONFIG_MEDIATEK_WATCHDOG=' "$o/host/stock.config"; then exit 1; fi
    echo "PASS stock watchdog and RTC configuration"
fi
[[ " $(fdtget -t s "$dtb" / compatible) " == *" xiaomi,cezanne "* ]]
[[ " $(fdtget -t s "$dtb" / compatible) " == *" mediatek,mt6885 "* ]]
[[ $(fdtget -t s "$dtb" "$rtc" compatible) == mediatek,mt6359p-rtc ]]
[[ $(fdtget -d okay -t s "$dtb" "$rtc" status) =~ ^ok(ay)?$ ]]
for tree in "${trees[@]}"; do
    [[ $(fdtget -t x "$tree" "$rtc" base) == 580 ]]
    [[ $(fdtget -t x "$tree" "$misc" base) == 580 ]]
    [[ $(fdtget -t s "$tree" "$misc" compatible) == mediatek,mt6359p-misc ]]
    [[ $(fdtget -t s "$tree" "${rtc%/*}" compatible) == mediatek,mt6359-pmic ]]
done
echo "PASS MT6359P RTC and misc nodes"
for header in module of of_platform platform_device reboot regmap string; do
    : > "$o/host/linux/$header.h"
done
grep -E '^#define MT6359P_RTC_(DSN_ID|BBPU|PDN1|WRTGR)[[:space:]]' \
    "$v/mt6359p/registers.h" > "$o/host/linux/mfd/mt6359p/registers.h"
grep -E '^#define (RTC_PDN1|RTC_BBPU_CBUSY|RTC_WRTGR_MT6359P|MTK_RTC_POLL_DELAY_US)[[:space:]]' \
    "$v/mt6397/rtc.h" > "$o/host/linux/mfd/mt6397/rtc.h"
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
    -fsanitize=undefined -fno-sanitize-recover=all -I"$o/host" \
    cezanne/reboot/test.c -o "$o/host/test"
"$o/host/test"
