#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=$(realpath "$GKI")
out=$(realpath -m "$SSPM_OUT")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$out/build"
cp j10-sspm.c layout.h "$out/build/"
echo 'obj-m += j10-sspm.o' > "$out/build/Kbuild"
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 W=1 M="$out/build" -j2 modules
cd "$out"
llvm-strip --strip-debug -o j10-sspm.ko build/j10-sspm.ko
modprobe --dump-modversions ./j10-sspm.ko > imports
for table in "$g"/{out,out-vendor}/Module.symvers "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'FILENAME==ARGV[1] {if ($3=="vmlinux") crc[$2]=$1; next}
         FILENAME==ARGV[2] {valid[$1]=1; next}
         {n++; if ($1!=crc[$2] || (!valid[$2] && $2!="module_layout")) {print "invalid",$2;bad=1}}
         END {print n,"imports";exit bad || !n}' "$table" "$g/dl/abi_symbollist.raw" imports
done
test -z "$(modinfo -F depends ./j10-sspm.ko)"
modinfo -F alias ./j10-sspm.ko | grep -F 'Cmediatek,sspm'
sha256sum j10-sspm.ko > SHA256SUMS
cat SHA256SUMS
