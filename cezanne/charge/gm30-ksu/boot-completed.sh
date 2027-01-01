#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
[ "$(getprop ro.product.device)" = cezanne ] || exit 0
case "$(uname -r)" in
    6.18.*) ;;
    *) exit 0 ;;
esac
[ -e /sys/class/power_supply/mtk-gauge/gm30_restore ] || exit 0

result=$("${0%/*}/gm30-restore" 2>&1)
rc=$?
/system/bin/log -t cezanne_gm30 "$result"
exit "$rc"
