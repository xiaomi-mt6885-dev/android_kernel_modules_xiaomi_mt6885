#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
dt=${1:-${BOARD_TEMP_DTB:-}}
tmp=$(mktemp -d)
trap 'rm -f "$tmp/test-ntc" "$tmp/test-charger-temp"; rmdir "$tmp"' EXIT
for test in test-ntc test-charger-temp; do
	"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined \
		-fno-sanitize-recover=all "cezanne/thermal/$test.c" -o "$tmp/$test"
	"$tmp/$test"
done

[[ -n "$dt" ]] || exit 0
trap 'echo "FAIL $dt line $LINENO: $BASH_COMMAND" >&2' ERR
[[ " $(fdtget -t s "$dt" / compatible) " == *" xiaomi,cezanne "* ]]
adc=/auxadc@11001000
[[ $(fdtget -t s "$dt" "$adc" compatible) == mediatek,mt6768-auxadc ]]
[[ $(fdtget -d okay -t s "$dt" "$adc" status) =~ ^ok(ay)?$ ]]
[[ $(fdtget -t x "$dt" "$adc" reg) == "0 11001000 0 1000" ]]
[[ $(fdtget -t u "$dt" "$adc" '#io-channel-cells') == 1 ]]
ph=$(fdtget -t x "$dt" "$adc" phandle)
[[ "$ph" != 0 && "$ph" != ffffffff ]]
for ch in 0 1 2; do
	n=$((ch + 1))
	node=/thermal-sensor$n
	[[ $(fdtget -d okay -t s "$dt" "$node" status) =~ ^ok(ay)?$ ]]
	[[ $(fdtget -t s "$dt" "$node" compatible) == "mediatek,mtboard-thermistor$n" ]]
	[[ $(fdtget -t s "$dt" "$node" io-channel-names) == "thermistor-ch$ch" ]]
	[[ $(fdtget -t x "$dt" "$node" io-channels) == "$ph $ch" ]]
done
echo "PASS merged Cezanne DT, AP AUXADC provider and thermistor channels 0/1/2"

adc=/i2c5@11F00000/subpmic@34/adc
[[ $(fdtget -t s "$dt" "$adc" compatible) == mediatek,mt6360-adc ]]
[[ $(fdtget -d okay -t s "$dt" "$adc" status) =~ ^ok(ay)?$ ]]
[[ $(fdtget -t u "$dt" "$adc" '#io-channel-cells') == 1 ]]
ph=$(fdtget -t u "$dt" "$adc" phandle)
[[ "$ph" == 770 ]]
for role in usb charger; do
	node=/j10-$role-temp
	if [[ "$role" == usb ]]; then name=ts; ch=10; else name=temp-jc; ch=8; fi
	[[ $(fdtget -d okay -t s "$dt" "$node" status) =~ ^ok(ay)?$ ]]
	[[ $(fdtget -t s "$dt" "$node" compatible) == "xiaomi,cezanne-$role-temp" ]]
	[[ $(fdtget -t s "$dt" "$node" io-channel-names) == "$name" ]]
	[[ $(fdtget -t u "$dt" "$node" io-channels) == "$ph $ch" ]]
done
echo "PASS MT6360 TS and TEMP_JC provider, channel indices and names"
