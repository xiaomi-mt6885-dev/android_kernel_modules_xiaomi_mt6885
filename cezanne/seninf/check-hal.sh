#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run as root with the manual modules already loaded. No service
# management, permission changes, or module loads.
set -eu
cd "$(dirname "$0")"
test "$(id -u)" = 0
case "$(uname -r)" in 6.18.39-android17-6-*) ;; *) exit 2 ;; esac
test -d /sys/module/j10_sen_enum
test ! -d /sys/module/j10_sen_test
test -c /dev/seninf

# The vendor search persists its partial camera inventory. Only restore
# values that existed before this test and still match this probe's result.
restore_prop() {
    current=$(getprop "$1") || return 1
    test "$current" != "$2" || return 0
    if test -z "$2" || test "$current" != "$3"; then
        echo "$1 changed unexpectedly or had no previous value. Check it manually." >&2
        return 1
    fi
    setprop "$1" "$2" && test "$(getprop "$1")" = "$2"
}

restore_inventory() {
    rc=$?
    trap - 0
    restore_prop "$info" "$prev" 'back_wide=imx682sunny;back_tele=none;back_ultra=none;' || rc=3
    restore_prop "$ext" "$prev_ext" 'front_main=none;back_macro=none;' || rc=3
    exit "$rc"
}

case "${1:-}" in
seninf)
    ./j10-sen-check
    ;;
search|logical)
    test -d /sys/module/j10_camera_enum
    test -c /dev/kd_camera_hw
    ./j10-camera-check
    info=persist.vendor.camera.mi.module.info
    ext=persist.vendor.camera.mi.module.infoext
    prev=$(getprop "$info")
    prev_ext=$(getprop "$ext")
    if test -z "$prev" || test -z "$prev_ext"; then
        echo "Camera inventory is incomplete. Skipping HAL search." >&2
        exit 3
    fi
    trap restore_inventory 0
    ;;
*)
    echo "usage: sh check-hal.sh seninf|search|logical" >&2
    exit 2
    ;;
esac
LD_LIBRARY_PATH=/vendor/lib64:/vendor/lib64/hw ./j10-sen-hal "$1"
