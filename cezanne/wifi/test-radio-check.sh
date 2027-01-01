#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run on an already booted J10 alongside the independently staged probe.
set -eu
cd "$(dirname "$0")"
test "$(uname -r)" = "6.18.39-android17-6-g17b650a4e41b-ab17093686-4k"
test "$(id -u)" = 0
test ! -e /sys/module/j10_radio_check
for mod in ccci_util_lib ccci_md_all; do
    grep "^$mod .* Live " /proc/modules || { echo "Waiting for $mod"; exit 1; }
done
for mod in conninfra wlan_drv_gen4m bt_drv_6885; do
    test ! -e "/sys/module/$mod" || { echo "$mod already loaded"; exit 1; }
done
sha256sum -c SHA256SUMS
insmod ./j10-radio-check.ko
trap 'rmmod j10_radio_check' EXIT
params=/sys/module/j10_radio_check/parameters
missing=$(cat "$params/missing")
echo "missing=$missing mpu_bound=$(cat "$params/mpu_bound")"
dmesg | grep -F 'j10-radio:' | tail -n 13
test "$missing" = 0
