#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{driver.inc,test}; rmdir "$tmp"' EXIT
# Compile the real fault, workqueue, LED, ioctl and PM callbacks with a fake bus.
awk '
  /^#define FLED_CURRENT|^static int torch_fault\(|^static long torch_ioctl\(|^static void torch_shutdown\(|^static int torch_suspend\(/ {emit=1}
  /^static void torch_free\(|^static int torch_open\(|^static const struct file_operations|^static void torch_remove\(|^static DEFINE_SIMPLE_DEV_PM_OPS/ {emit=0}
  emit
' cezanne/torch/j10-torch.c > "$tmp/driver.inc"
"${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$tmp" -Ikernel_device_modules-6.12/drivers/misc/mediatek/flashlight \
    cezanne/torch/test.c -o "$tmp/test"
"$tmp/test"
