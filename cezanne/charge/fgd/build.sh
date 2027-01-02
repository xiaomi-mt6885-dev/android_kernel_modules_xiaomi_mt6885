#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=$(realpath "$GKI")
out=$(realpath -m "$FGD_OUT")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$out/build"
cp j10-fgd.[ch] "$out/build/"
echo 'obj-m += j10-fgd.o' > "$out/build/Kbuild"
make -s -j2 -C "$g/common" ARCH=arm64 LLVM=1 O="$g/out-vendor" M="$out/build" W=1 modules
cd "$out"
llvm-strip --strip-debug -o j10-fgd.ko build/j10-fgd.ko
modprobe --dump-modversions ./j10-fgd.ko > imports
for table in "$g"/{out,out-vendor}/Module.symvers; do
    awk 'NR==FNR { if ($3=="vmlinux") v[$2]=$1; next }
         { n++; if (v[$2] != $1) { print "CRC mismatch", $2; bad=1 } }
         END { if (!n || bad) exit 1; print n, "FGD imports match" }' "$table" imports
done
awk 'NR==FNR { k[$1]=1; next } !($2 in k) && $2 != "module_layout" { print "Not in KMI:", $2; bad=1 } END {exit bad}' "$g/out/abi_symbollist.raw" imports
sha256sum j10-fgd.ko > SHA256SUMS
