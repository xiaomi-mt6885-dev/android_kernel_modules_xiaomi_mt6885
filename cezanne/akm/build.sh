#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
o=$(realpath -m "${OUT:-../out}/akm068")
b=$o/build
mkdir -p "$b" "$o/ko"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
sha256sum -c cezanne/akm/sources.sha256
cp ../stock/include/uapi/linux/akm09970.h cezanne/akm/j10-akm09970.c "$b/"
echo 'obj-m += j10-akm09970.o' > "$b/Kbuild"
make -s -C "$g/common" O="$g/out" M="$b" ARCH=arm64 LLVM=1 W=1 modules
ko=$o/ko/j10-akm09970.ko
llvm-strip --strip-debug -o "$ko" "$b/j10-akm09970.ko"
modprobe --dump-modversions "$ko" | awk '
    NR==FNR {crc[$2]=$1; next}
    {n++}
    crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
    END {print n, "symbols checked"; exit failed || !n}' "$g/out/Module.symvers" -
modinfo -F vermagic "$ko"
( cd "$o"; sha256sum ko/j10-akm09970.ko > SHA256SUMS; sha256sum -c SHA256SUMS )
