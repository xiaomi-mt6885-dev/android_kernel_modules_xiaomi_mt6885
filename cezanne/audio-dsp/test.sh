#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -f -- "$tmp/test" "$tmp/mock-io.inc"; rmdir "$tmp"' EXIT
a=../../../stock/drivers/misc/mediatek
# Compile the production transfer functions against a bounded MMIO array.
{
  sed -n '/^struct j10_box {/,/^};/p; /^static inline void j10_write_words/,/^#endif/{ /^#endif/!p; }' j10-mailbox.h
  sed -n '/^static struct j10_box boxes/,/^static void unmap_all/{ /^static void unmap_all/!p; }' j10-audio-ipi.c
  echo '#define tx_lock vow_tx_lock'
  sed -n '/^static struct j10_box vow/,/^static int __init/{ /^static int __init/!p; }' j10-vow-ipi.c
} > "$tmp/mock-io.inc"
for cc in gcc clang; do
  "$cc" -Wall -Wextra -Werror -fsanitize=undefined -o "$tmp/test" test-layout.c
  "$tmp/test"
  "$cc" -std=gnu2x -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$tmp" -I"$a/audio_ipi/common/framework" -I"$a/vow/mt6885" -I"$a/scp/mt6885" \
    -O2 -o "$tmp/test" test.c
  "$tmp/test"
done
python3 -B check.py "${1:-../../../out/j10-069/pd096/pack/merged.dtb}"
