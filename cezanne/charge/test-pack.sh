#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{pack.inc,test}; rmdir "$tmp"' EXIT
d=kernel_device_modules-6.12/drivers/power/supply
awk '
  /^static int j10_(quse|charge_uah)\(/ { emit=1 }
  emit
  /^}/ { emit=0 }
' "$d/mtk-battery-manager.c" > "$tmp/pack.inc"
"${CC:-cc}" -I"$tmp" -std=gnu11 -O2 -Wall -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all cezanne/charge/test-pack.c -o "$tmp/test"
"$tmp/test"

if [[ $# -gt 0 ]]; then
	[[ " $(fdtget "$1" / compatible) " == *" xiaomi,cezanne "* ]]
	echo 'PASS J10 board selection'
fi
