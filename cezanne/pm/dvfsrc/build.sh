#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=$(realpath "$GKI")
out=$(realpath -m ../../../../out/j10-069/all106/dvfsrc)
mkdir -p "$out"/{build,tmp,gki}
export PATH="$g/toolchain/clang-r596125/bin:$PATH" TMPDIR="$out/tmp"
cp -a "$g/out/." "$out/gki/"
cp j10-dvfsrc.c sample.h ../mmopp/{constraints.h,j10-mmopp.h} "$out/build/"
echo 'obj-m += j10-dvfsrc.o' > "$out/build/Kbuild"
make -s -C "$g/common" O="$out/gki" ARCH=arm64 LLVM=1 W=1 M="$out/build" -j2 modules
cd "$out"
llvm-strip --strip-debug -o j10-dvfsrc.ko build/j10-dvfsrc.ko
llvm-readelf -h j10-dvfsrc.ko | grep AArch64
modprobe --dump-modversions ./j10-dvfsrc.ko > imports
for table in "$g"/{out,out-vendor}/Module.symvers "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'FILENAME==ARGV[1] {if ($3=="vmlinux") crc[$2]=$1; next}
         FILENAME==ARGV[2] {valid[$1]=1; next}
         {n++; if ($1!=crc[$2] || (!valid[$2] && $2!="module_layout")) {print "invalid",$2;bad=1}}
         END {print n,"imports";exit bad || !n}' "$table" "$g/dl/abi_symbollist.raw" imports
done
test -z "$(modinfo -F depends ./j10-dvfsrc.ko)"
modinfo -F alias ./j10-dvfsrc.ko | grep -F 'Cmediatek,dvfsrc'
modinfo -F vermagic ./j10-dvfsrc.ko
if grep -E 'writel|regmap_write|rwmmio_write|clk_enable|clk_prepare|regulator_set|request_threaded_irq|update_bits' imports; then exit 1; fi
sha256sum j10-dvfsrc.ko > SHA256SUMS
cat SHA256SUMS
