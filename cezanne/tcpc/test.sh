#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/linux/*.h "$tmp"/linux/usb/tcpci.h "$tmp"/test; rmdir "$tmp"/linux/usb "$tmp"/linux "$tmp"' EXIT
mkdir -p "$tmp/linux/usb"
for file in i2c module of bitfield; do : > "$tmp/linux/$file.h"; done
awk '/^#define TCPC_(VENDOR_ID|PRODUCT_ID|ROLE_CTRL|CC_STATUS|POWER_STATUS)[_[:space:]]/ { print }' \
	"$g/common/include/linux/usb/tcpci.h" > "$tmp/linux/usb/tcpci.h"
"${CC:-cc}" -std=gnu11 -Wall -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all \
	-I"$tmp" cezanne/tcpc/test.c -o "$tmp/test"
"$tmp/test"
if [[ $# -gt 0 ]]; then
	dt=$1
	bus=/i2c5@11F00000
	node=$bus/usb_type_c@4e
	[[ " $(fdtget -t s "$dt" / compatible) " == *" xiaomi,cezanne "* ]]
	[[ $(fdtget -t s "$dt" /aliases i2c5) == "$bus" ]]
	[[ $(fdtget -t x "$dt" "$bus" id) == 5 ]]
	[[ $(fdtget -t s "$dt" "$bus" status) =~ ^ok(ay)?$ ]]
	[[ $(fdtget -t s "$dt" "$node" compatible) == mediatek,usb_type_c ]]
	[[ $(fdtget -t x "$dt" "$node" reg) == 4e ]]
	[[ $(fdtget -t s -d okay "$dt" "$node" status) =~ ^ok(ay)?$ ]]
	echo 'PASS J10 Type-C node, bus and address'
fi
