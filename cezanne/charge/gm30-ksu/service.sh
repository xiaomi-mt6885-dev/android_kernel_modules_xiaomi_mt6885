#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# A bounded fallback for boots where the boot-completed hook did not run.
mod="${0%/*}"
[ "$(getprop ro.product.device)" = cezanne ] || exit 0
case "$(uname -r)" in 6.18.*) ;; *) exit 0 ;; esac
i=0
while [ "$i" -lt 90 ]; do
    [ ! -e "$mod/disable" ] && [ ! -e "$mod/remove" ] || exit 0
    [ "$(getprop persist.sys.safemode)" != 1 ] || exit 0
    if [ "$(getprop sys.boot_completed)" = 1 ]; then
        sleep 25
        [ "$(getprop sys.boot_completed)" = 1 ] || exit 0
        exec /system/bin/sh "$mod/boot-completed.sh"
    fi
    i=$((i + 1))
    sleep 2
done
exit 0
