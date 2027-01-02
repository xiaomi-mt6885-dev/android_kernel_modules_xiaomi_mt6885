#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
mod="${0%/*}"
[ "$(getprop ro.product.device)" = cezanne ] || exit 0
case "$(uname -r)" in 6.18.*) ;; *) exit 0 ;; esac

psy=/sys/class/power_supply
record=/mnt/vendor/nvcfg/fg/old_fg_data
attempt=0
while :; do
    [ ! -e "$mod/disable" ] && [ ! -e "$mod/remove" ] || exit 0
    [ "$(getprop persist.sys.safemode)" != 1 ] || exit 0
    # An earlier hook or the ROM may have provided a valid count, including 0.
    cycles=$(cat "$psy/battery/cycle_count" 2>/dev/null) || cycles=
    case "$cycles" in ''|*[!0-9]*) ;; *) exit 0 ;; esac
    if [ -e "$psy/mtk-gauge/gm30_restore" ] && [ -r "$record" ]; then
        break
    fi
    if [ "$attempt" -ge 10 ]; then
        /system/bin/log -t cezanne_gm30 "restore skipped, record or opt-in node not ready"
        exit 0
    fi
    attempt=$((attempt + 1))
    sleep 2
done

# The importer independently validates both files. The driver rejects repeat imports.
result=$("$mod/gm30-restore" 2>&1)
rc=$?
/system/bin/log -t cezanne_gm30 "$result"
exit "$rc"
