#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Usage: bash test-v010.sh /path/to/patched/v010
set -euo pipefail
[[ $# == 1 ]] || { echo "Usage: $0 /path/to/patched/v010" >&2; exit 2; }
src=$(realpath -e "$1")
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -f -- "$tmp/irq-types.h" "$tmp/irq-functions.h" "$tmp/test-irq" "$tmp/context-init.h" "$tmp/test-init"; rmdir "$tmp"' EXIT
export TMPDIR="$tmp"
# Use the actual v010 IRQ layout and both function bodies, excluding kernel headers.
awk '/^(enum gps_dl_irq_(index_enum|trigger_type)|struct gps_each_irq(_cfg)?) *\{/ {on=1}
     on {print}
     /^};/ {on=0}' "$src/hal/inc/gps_dl_isr.h" > "$tmp/irq-types.h"
awk '/^int gps_dl_linux_irqs_(register|unregister)\(/ {on=1; n++}
     on {print}
     /^}/ {on=0}
     END {if (n!=2 || on) exit 1}' "$src/linux/gps_dl_linux.c" > "$tmp/irq-functions.h"
awk '/^int gps_dl_device_context_init\(void\)/ {on=1; n++}
     on {print}
     /^}/ {on=0}
     END {if (n!=1 || on) exit 1}' "$src/linux/gps_data_link_devices.c" > "$tmp/context-init.h"
for test in test-irq test-init; do
    "${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -O1 -g -I"$tmp" \
        -fsanitize=undefined -fno-sanitize-recover=all "$here/$test.c" -o "$tmp/$test"
    "$tmp/$test"
done
