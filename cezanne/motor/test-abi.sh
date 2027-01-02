#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
root=$(realpath "$src/../../..")
out=$(realpath "$1")/host
mkdir -p "$out"
export TMPDIR="$out"
stock="$root/stock/drivers/misc/mediatek/drv8846.c"
header="$root/stock/include/uapi/linux/drv8846.h"
echo "cd40c4f7203c9919a769a50df564739af483349d42d7e9cdc231bae520438ed9  $stock" | sha256sum -c -
echo "927d0b6e8e8196407906844c068ed1d8f8990503b57b6bd970a6977c1f7aa428  $header" | sha256sum -c -
sed -n '/^static ssize_t drv8846_.*_show(/,/^}/p' "$stock" > "$out/stock.inc"
sed -n '/^static ssize_t debug_show(/,/^}/p
        /^static ssize_t tuning_show(/,/^}/p
        /^static long motor_ioctl(/,/^}/p
        /^static __poll_t motor_poll(/,/^}/p' "$src/j10-drv8846.c" > "$out/actual.inc"
grep -Fxq 'static DEVICE_ATTR_RO(debug);' "$src/j10-drv8846.c"
grep -Fxq 'static DEVICE_ATTR_RO(tuning);' "$src/j10-drv8846.c"
for cc in gcc clang; do
    "$cc" -Wall -Wextra -Werror -Wno-unused-parameter -O2 -std=gnu11 -no-pie \
        -fsanitize=undefined,address -fno-sanitize-recover=all -I"$out" \
        -iquote "$root/stock/include/uapi/linux" "$src/test-abi.c" -o "$out/abi-$cc"
    "$out/abi-$cc"
done
