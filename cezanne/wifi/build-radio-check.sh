#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
v=$(realpath "$here/../../kernel_device_modules-6.12/drivers/misc/mediatek")
g=$(realpath -e "${GKI:-$HOME/cannon/gki-6.18.39}")
md=$(realpath -e "${MD_SYMVERS:?set MD_SYMVERS to the CCCI Module.symvers}")
out=$(realpath -m "${RADIO_CHECK_OUT:-$here/../../../out/radio-check}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$out"
stage=$(mktemp -d "$out/build.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
cp "$here/j10-radio-check.c" "$stage/"
printf 'obj-m += j10-radio-check.o\n' > "$stage/Kbuild"
make -s -C "$g/common" O="$g/out-vendor" M="$stage" KBUILD_EXTRA_SYMBOLS="$md" \
    ARCH=arm64 LLVM=1 KCFLAGS="-I$v -I$v/include" modules
cd "$stage"
mod=j10-radio-check.ko
llvm-strip --strip-debug "$mod"
deps=$(modinfo -F depends "$mod")
case "$deps" in
    ccci_util_lib,ccci_md_all|ccci_md_all,ccci_util_lib) ;;
    *) echo "Unexpected dependencies $deps" >&2; exit 1 ;;
esac
for table in "$g"/{out,out-vendor}/Module.symvers; do
    modprobe --dump-modversions "$mod" | awk '
       FILENAME!="-" {crc[$2]=$1; next}
       {count++}
       crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
       END {if (failed || !count) exit 1; print count, "verified CRCs with", ARGV[1]}
    ' "$table" "$md" -
done
install -m 0644 "$mod" "$out/"
cd "$out"
sha256sum "$mod" > SHA256SUMS
sha256sum -c SHA256SUMS
install -m 0755 "$here/test-radio-check.sh" "$out/"
