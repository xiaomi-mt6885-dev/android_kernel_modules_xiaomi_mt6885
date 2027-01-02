#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
mod="${0%/*}"
case "$1" in
    post-fs-data|boot-completed) tries=1 ;;
    service) tries=6 ;;
    *) exit 1 ;;
esac
while :; do
    [ ! -e "$mod/disable" ] && [ ! -e "$mod/remove" ] || exit 0
    safe=$(/system/bin/getprop persist.sys.safemode) || exit 1
    [ "$safe" != 1 ] || exit 0
    [ "$(/system/bin/getprop ro.product.vendor.device)" = cezanne ] || exit 0
    case "$(/system/bin/uname -r)" in 6.18.*-android17-*) ;; *) exit 0 ;; esac
    [ "$(/system/bin/getenforce)" = Enforcing ] || exit 0
    rc=0
    "$mod/heap-permissions" || rc=$?
    tries=$((tries - 1))
    if [ "$rc" = 75 ] && [ "$tries" -gt 0 ]; then
        /system/bin/sleep 1
        continue
    fi
    /system/bin/log -t cezanne_media_heaps "stage=$1 rc=$rc" || :
    case "$rc" in 0|2|75) exit 0 ;; *) exit "$rc" ;; esac
done
