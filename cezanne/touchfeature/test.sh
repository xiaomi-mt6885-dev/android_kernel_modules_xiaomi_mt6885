#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
dt=$(realpath "$1")
out=$(realpath "$TOUCH_OUT")
cd "$(dirname "$0")"
d=../../../stock/drivers/input/touchscreen
test "$(fdtget -ts "$dt" /xiaomi_touch touch,name)" = xiaomi-touch
test "$(fdtget -ts "$dt" /xiaomi_touch compatible)" = xiaomi-touch
case "$(fdtget -ts "$dt" /xiaomi_touch status)" in ok|okay) ;; *) exit 1 ;; esac
node=/i2c0@11015000/gt9896@5d
test "$(fdtget -ts "$dt" "$node" compatible)" = goodix,gt9896
test "$(fdtget -tx "$dt" "$node" reg)" = 5d
test "$(fdtget -tu "$dt" "$node" goodix,panel-max-w)" = 256
sed -n '/^#define MAX_CONTACTS/,/^static int ts_read(/{ /^static int ts_read(/!p; }
        /^static bool valid_sum(/,/^\/\* The J10 package/{ /^\/\* The J10 package/!p; }' \
        "$out/build/gt9896.c" > "$out/actual.inc"
{
    sed -n '/^#define VALUE_TYPE_SIZE/p; /^enum .*MODE_/,/^};/p' "$d/xiaomi/xiaomi_touch.h"
    grep '^#define GTP_GAME_CMD' "$d/GT9896/goodix_ts_core.h"
    sed -n '/^#define PANEL_ORIENTATION_DEGREE/p; /^static void gtp_set_cur_value_work(.*)$/,/^}/p' "$d/GT9896/goodix_ts_core.c"
} > "$out/stock.inc"
sed -n '/^struct j10_touch {/,/^static const struct file_operations/{ /^static const struct file_operations/!p; }' \
        "$out/build/j10-touchfeature.c" | sed 's/struct mutex lock;/bool lock;/' > "$out/ioctl.inc"
for cc in gcc clang; do
    "$cc" -O2 -Wall -Wextra -Werror -Wno-unused-parameter -std=gnu11 -no-pie \
        -fsanitize=address,undefined -fno-sanitize-recover=all -I"$out" test.c -o "$out/test-$cc"
    "$out/test-$cc"
done
(cd "$out"; sha256sum -c SHA256SUMS)
