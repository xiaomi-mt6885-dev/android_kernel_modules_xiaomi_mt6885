#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -f "$tmp/custom.inc" "$tmp/stock.h" "$tmp/host"; rmdir "$tmp"' EXIT
d=../../../../stock/drivers/power/supply/mediatek/battery_cezanne
sed -n '/^#define FGD_NL_\(MAGIC\|MSG_MAX_LEN\|MSG_T_HDR_LEN\) /p; /^enum Fg_daemon_cmds {/,/^};/p; /^struct fgd_nl_msg_t {/,/^};/p' "$d/mtk_battery_internal.h" > "$tmp/stock.h"
grep '^#define NETLINK_FGD ' "$d/mtk_battery.c" >> "$tmp/stock.h"
sed -n '/^int get_customized_.*(int /,/^}/p' "$d/mtk_battery_core.c" > "$tmp/custom.inc"
for cc in gcc clang; do
    "$cc" -std=gnu11 -Wall -Wextra -Werror -no-pie -fsanitize=undefined,address -I"$tmp" test.c -o "$tmp/host"
    "$tmp/host"
done
