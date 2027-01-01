#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Test the staged WMT code using the real Xaga ConnFEM ABI.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
x=${XAGA:-$HOME/xaga/xaga-6.12-kernel}
src=$x/vendor/mediatek/kernel_modules/connectivity
rev=c56c40f5da138514b29eb07aef915aeff27a8594
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{btmtk_mt66xx.c,btmtk_mt66xx.c.orig,btmtk_mt66xx.c.rej,connfem_api.h,command.inc,test}; rmdir "$tmp"' EXIT
git -C "$src/connfem/include" show "$rev:./connfem_api.h" > "$tmp/connfem_api.h"
if (( $# )); then
    cp "$1/bt/6885/btif/btmtk_mt66xx.c" "$tmp/"
else
    git -C "$src/bt/mt66xx/6885/btif" show "$rev:./btmtk_mt66xx.c" > "$tmp/btmtk_mt66xx.c"
    patch --batch --fuzz=0 -d "$tmp" -p4 < "$here/connfem.patch"
fi
sed -n '/^static int32_t btmtk_intcmd_send_connfem_cmd(void)$/,/^}$/p' \
    "$tmp/btmtk_mt66xx.c" > "$tmp/command.inc"
"${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -I"$tmp" -no-pie \
    -fsanitize=address,undefined -fno-sanitize-recover=all "$here/test.c" -o "$tmp/test"
"$tmp/test"
