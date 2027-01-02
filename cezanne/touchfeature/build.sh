#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=$(realpath "$GKI")
out=$(realpath -m "$TOUCH_OUT")
m="$out/build"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$m" "$out/ko"
echo '604a6d74e9067c6c662aec0ee530abb10dd6a538db15cb6546fdc1d0dedaf8a6  ../gt9896.c' | sha256sum -c -
cp ../gt9896.c modes.h api.h j10-touchfeature.c "$m/"
patch -s -F0 -d "$m" -p0 < gt9896.patch
echo 'obj-m += gt9896.o j10-touchfeature.o' > "$m/Kbuild"
make -s -C "$g/common" O="$g/out" M="$m" ARCH=arm64 LLVM=1 -j2 W=1 modules
cd "$out"
for name in gt9896 j10-touchfeature; do
    llvm-strip --strip-debug -o "ko/$name.ko" "build/$name.ko"
    modprobe --dump-modversions "ko/$name.ko" > "$name.imports"
done
modprobe --show-exports ko/gt9896.ko > exports
grep -w j10_gt9896_feature exports
grep -w j10_gt9896_feature j10-touchfeature.imports
test "$(modinfo -F depends ko/j10-touchfeature.ko)" = gt9896
for sym in "$g"/{out,out-vendor}/Module.symvers; do
    awk 'FILENAME==ARGV[1] {if ($3=="vmlinux") crc[$2]=$1; next}
         FILENAME==ARGV[2] {abi[$1]=1; next}
         FILENAME==ARGV[3] {if ($2=="j10_gt9896_feature") {crc[$2]=$1;abi[$2]=1}; next}
         {n++; if (crc[$2]!=$1 || (!abi[$2] && $2!="module_layout")) {print "bad import",$2;bad=1}}
         END {print n,"imports";exit bad || !n}' "$sym" "$g/dl/abi_symbollist.raw" exports *.imports
done
sha256sum ko/*.ko > SHA256SUMS
cat SHA256SUMS
