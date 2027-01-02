# SPDX-License-Identifier: GPL-2.0-only
[ "$(getprop ro.product.vendor.device)" = cezanne ] || abort "Requires Cezanne"
for file in post-fs-data.sh service.sh boot-completed.sh apply.sh heap-permissions; do
    set_perm "$MODPATH/$file" 0 0 0700
done
