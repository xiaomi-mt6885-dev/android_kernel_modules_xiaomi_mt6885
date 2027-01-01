#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Stage the firmware-enabled J10 implementation after the MT6885 port patch.
set -euo pipefail
here=$(realpath "$(dirname "$0")")
src=${XAGA:-$HOME/xaga/xaga-6.12-kernel}/vendor/mediatek/kernel_modules/connectivity/connfem
rev=c56c40f5da138514b29eb07aef915aeff27a8594
stage=$(realpath "${1:?Pass the disposable staged connfem directory}")
test -f "$stage/connfem_module.c"
test "$stage" != "$(realpath "$src")"
git -C "$src" show "$rev:./include/connfem_api.h" | cmp - "$stage/include/connfem_api.h"
tmp=$(mktemp -d "$stage/j10.XXXXXXXX")
trap 'rm -f "$tmp"/connfem_module.c{,.orig,.rej}; rmdir "$tmp"' EXIT
git -C "$src" show "$rev:./connfem_module.c" > "$tmp/connfem_module.c"
patch --batch --fuzz=0 -d "$tmp" -p1 < "$here/j10.patch"
sed -i 's/^static bool registration_only = true;$/static bool registration_only = false;/' "$tmp/connfem_module.c"
grep -Fxq 'static bool registration_only = false;' "$tmp/connfem_module.c"
bash "$here/test.sh" "$tmp" firmware
mv "$tmp/connfem_module.c" "$stage/connfem_module.c"
