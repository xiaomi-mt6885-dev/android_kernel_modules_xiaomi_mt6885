#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# The vendor ueventd configuration on J10 predates DMA-BUF heaps.
# Apply only to the two unconfigured character devices after coldboot.
set -eu
mod="${0%/*}"
[ ! -e "$mod/disable" ] && [ ! -e "$mod/remove" ] || exit 0
[ "$(/system/bin/getprop persist.sys.safemode)" != 1 ] || exit 0
[ "$(/system/bin/getprop ro.product.vendor.device)" = cezanne ] || exit 0
case "$(/system/bin/uname -r)" in 6.18.*-android17-*) ;; *) exit 0 ;; esac
[ "$(/system/bin/getenforce)" = Enforcing ] || exit 0

check_heap() {
    local node="/dev/dma_heap/$1" devno major minor
    [ ! -L "$node" ] && [ -c "$node" ] || return 1
    [ "$(/system/bin/stat -c '%u:%g:%a' "$node")" = 0:0:600 ] || return 1
    [ "$(/system/bin/ls -Zd "$node" | /system/bin/awk '{print $1}')" = u:object_r:dmabuf_system_heap_device:s0 ] || return 1
    IFS=: read -r major minor < "/sys/class/dma_heap/$1/dev" || return 1
    devno=$(printf '%x:%x' "$major" "$minor") || return 1
    [ "$(/system/bin/stat -c '%t:%T' "$node")" = "$devno" ]
}

check_heap mtk_mm && check_heap mtk_mm-uncached || exit 0
set -- /dev/dma_heap/mtk_mm /dev/dma_heap/mtk_mm-uncached
# Remove write access before changing owner. Restore defaults on error.
if ! /system/bin/chmod 0400 "$@" || ! /system/bin/chown 1000:1006 "$@" ||
   ! /system/bin/chmod 0440 "$@"; then
    /system/bin/chown 0:0 "$@" && /system/bin/chmod 0600 "$@"
    exit 1
fi
