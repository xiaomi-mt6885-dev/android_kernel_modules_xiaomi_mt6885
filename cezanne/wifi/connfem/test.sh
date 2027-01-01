#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
stage=$(realpath "${1:?Pass the staged ConnFEM build directory}")
test -f "$stage/connfem_module.c"
case "${2:-registration}" in
    registration) expected=1 ;;
    firmware) expected=0 ;;
    *) echo "Expected registration or firmware" >&2; exit 2 ;;
esac
tmp=$(mktemp -d "$stage/test.XXXXXXXX")
trap 'rm -f "$tmp"/{init.inc,test}; rmdir "$tmp"' EXIT
src=$stage/connfem_module.c
grep -qx 'module_init(connfem_mod_init);' "$src"
grep -qx 'module_param(registration_only, bool, 0444);' "$src"
sed -n '/^struct connfem_cdev_context {/,/^};/p
        /^static struct connfem_cdev_context connfem_cdev_ctx;/p
        /^static const struct file_operations connfem_dev_fops = {/,/^};/p
        /^static bool registration_only = /p
        /^static void connfem_release_context(void)$/,/^module_param(registration_only,/ {
            /^module_param/!p
        }' "$src" > "$tmp/init.inc"
"${CC:-cc}" -DEXPECT_REGISTRATION_ONLY="$expected" -std=gnu11 -O2 -Wall -Werror -I"$tmp" -no-pie \
    -fsanitize=address,undefined -fno-sanitize-recover=all "$here/test.c" -o "$tmp/test"
"$tmp/test"
