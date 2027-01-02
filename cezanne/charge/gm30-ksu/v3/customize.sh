# SPDX-License-Identifier: GPL-2.0-only
device=$(getprop ro.product.vendor.device)
[ -n "$device" ] || device=$(getprop ro.product.device)
[ "$device" = cezanne ] || abort "Requires Cezanne"
for file in boot-completed.sh service.sh gm30-restore; do
    set_perm "$MODPATH/$file" 0 0 0700
done
