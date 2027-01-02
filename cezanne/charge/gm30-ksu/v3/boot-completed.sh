#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "${0%/*}" || exit 1
device=$(/system/bin/getprop ro.product.vendor.device)
[ -n "$device" ] || device=$(/system/bin/getprop ro.product.device)
[ "$device" = cezanne ] || exit 0
case "$(/system/bin/uname -r)" in 6.18.*) ;; *) exit 0 ;; esac

boot_wait=90
ready_wait=60
started=0
while :; do
    [ ! -e disable ] && [ ! -e remove ] || exit 0
    safe=$(/system/bin/getprop persist.sys.safemode)
    [ "$safe" != 1 ] || exit 0
    boot=$(/system/bin/getprop sys.boot_completed)
    if [ "$boot" != 1 ]; then
        [ "$started" = 0 ] || exit 0
        if [ "$boot_wait" -eq 0 ]; then
            result="stage=boot-timeout"
            rc=0
            break
        fi
        boot_wait=$((boot_wait - 1))
    else
        started=1
        rc=0
        result=$(./gm30-restore 2>&1) || rc=$?
        [ "$rc" = 75 ] || break
        if [ "$ready_wait" -eq 0 ]; then
            result="timeout $result"
            rc=1
            break
        fi
        ready_wait=$((ready_wait - 1))
    fi
    /system/bin/sleep 2
done
/system/bin/log -t cezanne_gm30 "hook=${1:-boot-completed} $result" || :
exit "$rc"
