#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=${GKI:-$HOME/cannon/gki-6.18.39}
o=$(realpath -m "${TYPEC_AUDIO_OUT:-../../../out/j10-069/all106/typec-audio}")
base=$(realpath "${TYPEC_AUDIO_BASE:-../../../out/j10-069/all105/combined}")
b="$o/build"
mkdir -p "$b" "$o/ko"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out-vendor/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
python3 ../charge/pd/check_dt.py "$base/merged.dtb"
python3 check_board.py "$base/merged.dtb" "$base/graphics.load" "$o/graphics.load"
name=j10-fsa4480
cp "../peripherals/$name.c" "$b/"
echo "983e079979df3742653849b58803bf5b67ba1083be85c7d34526e2a2bb6dbdfd  $b/$name.c" | sha256sum -c -
patch -s -F0 -d "$b" -p0 < fsa.patch
echo "obj-m += $name.o" > "$b/Kbuild"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$b" ARCH=arm64 LLVM=1 modules
ko="$o/ko/$name.ko"
llvm-strip --strip-debug -o "$ko" "$b/$name.ko"
for table in "$g/out/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
  modprobe --dump-modversions "$ko" | awk '
    FILENAME==ARGV[1] {abi[$1]=1; next}
    FILENAME==ARGV[2] {crc[$2]=$1; next}
    {n++}
    crc[$2]!=$1 || (!($2 in abi) && $2!="module_layout") {print "bad import", $2, $1, crc[$2]; failed=1}
    END {print n, "imports checked"; exit failed || !n}' "$g/dl/abi_symbollist.raw" "$table" -
done
test -z "$(modinfo -F depends "$ko")"
modinfo -F vermagic "$ko"
(cd "$o"; sha256sum ko/j10-fsa4480.ko graphics.load > SHA256SUMS; sha256sum -c SHA256SUMS)
