# SPDX-License-Identifier: GPL-2.0-only
[ "$(getprop ro.product.device)" = cezanne ] || abort "Requires Cezanne"
set_perm "$MODPATH/boot-completed.sh" 0 0 0700
set_perm "$MODPATH/service.sh" 0 0 0700
set_perm "$MODPATH/gm30-restore" 0 0 0700
