#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
common=${GKI:-$HOME/cannon/gki-6.18.39}/common
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{*.c,*.orig,*.rej,amp.inc,test}; rmdir "$tmp"' EXIT

# Apply the build patch to private copies. Leave the ACK tree untouched.
cp "$common"/sound/soc/codecs/{cs35l41,wm_adsp}.c "$tmp/"
patch -s --batch --fuzz=0 -d "$tmp" -p0 < cezanne/j10-amp.patch
awk '
  /^#define CS35L41_(GLOBAL_CLK_CTRL|GLOBAL_FS_(MASK|SHIFT)|SP_(FORMAT|HIZ_CTRL|RX_WL|TX_WL)|AMP_DIG_VOL_CTRL|AMP_INV_PCM_(MASK|SHIFT)|ASP_DOUT_HIZ_MASK|ASP_(WIDTH_(TX|RX)|(TX|RX)_WL)_(MASK|SHIFT))[[:space:]]/ { print }
' "$common/include/sound/cs35l41.h" > "$tmp/amp.inc"
awk '
  /^struct cs35l41_global_fs_config \{/ { emit=1 }
  /^static int cs35l41_get_clk_config\(/ { emit=0 }
  /^static int cs35l41_set_pdata\(/ { emit=1; pdata=1 }
  emit
  pdata && /^}/ { exit }
' "$tmp/cs35l41.c" >> "$tmp/amp.inc"
"${CC:-cc}" -I"$tmp" -std=gnu11 -O2 -Wall -Werror -fsanitize=undefined \
	-fno-sanitize-recover=all cezanne/audio-test/test.c -o "$tmp/test"
"$tmp/test"

if [[ $# -gt 0 ]]; then
	dt=$1
	[[ " $(fdtget "$dt" / compatible) " == *" xiaomi,cezanne "* ]]
	bus=$(fdtget "$dt" /aliases i2c7)
	for addr in 40 41; do
		amp=$bus/cs35l41@$addr
		[[ $(fdtget "$dt" "$amp" compatible) == cirrus,cs35l41 ]]
		[[ $(fdtget -t x "$dt" "$amp" reg) == "$addr" ]]
		[[ $(fdtget -d okay "$dt" "$amp" status) =~ ^ok(ay)?$ ]]
	done
	fdtget "$dt" "$bus/cs35l41@40" cirrus,invert-pcm >/dev/null
	if fdtget "$dt" "$bus/cs35l41@41" cirrus,invert-pcm &>/dev/null; then
		echo 'Unexpected receiver polarity inversion' >&2
		exit 1
	fi
	echo 'PASS J10 I2C7 speaker and receiver wiring'
fi
