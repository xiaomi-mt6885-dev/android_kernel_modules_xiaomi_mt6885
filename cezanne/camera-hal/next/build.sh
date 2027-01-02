#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
root=$(realpath ../../../..)
g="$HOME/cannon/gki-6.18.39"
out="$root/out/j10-069/all106/camera-next"
stage="$out/build"
stock="$root/stock/drivers/misc/mediatek/imgsensor"
v="$stock/src/common/v1_1"
sensor="$v/imx682sunny_mipi_raw"
mkdir -p "$stage" "$out/ko"
sha256sum -c base.sha256
(cd "$v"; sha256sum -c -) < stock.sha256
python3 -B ../prepare.py --idle "$sensor" "$stage"
python3 -B stage.py "$sensor" "$stage"
cp ../{j10-camera-idle.c,test-exposure.h} ../../imgsensor/imx682-id.h more.h "$stage"
cc=(-std=gnu11 -O2 -Wall -Werror -I"$stage")
ref=(-I.. -I"$stock/inc" -I"$sensor" -D_XIAOMI_CEZANNE_ -fno-strict-aliasing)
gcc "${cc[@]}" "${ref[@]}" ../metadata.c -o "$out/metadata"
"$out/metadata" > "$stage/data.h"
cmp "$stage/data.h" "$root/out/j10-069/all106/cam-followup/idle/data.h"
for compiler in gcc clang; do
    "$compiler" "${cc[@]}" "${ref[@]}" -fsanitize=undefined -fno-sanitize-recover=all generate.c -o "$out/generate-$compiler"
    "$out/generate-$compiler" > "$out/descriptors-$compiler.h"
done
cmp "$out/descriptors-gcc.h" "$out/descriptors-clang.h"
cp "$out/descriptors-gcc.h" "$stage/descriptors.h"
printf 'ccflags-y := -DJ10_IDLE\nobj-m += j10-camera-idle.o\n' > "$stage/Kbuild"
hostpath=$PATH
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out-vendor/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$stage" ARCH=arm64 LLVM=1 modules
ko="$out/ko/j10-camera-idle.ko"
llvm-strip --strip-debug -o "$ko" "$stage/j10-camera-idle.ko"
modprobe --dump-modversions "$ko" > "$out/module.versions"
for table in "$g/out/Module.symvers" "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
  awk '
    FILENAME==ARGV[1] {abi[$1]=1; next}
    FILENAME==ARGV[2] {crc[$2]=$1; next}
    {n++}
    crc[$2]!=$1 || (!($2 in abi) && $2!="module_layout") {print "bad import", $2, $1, crc[$2]; failed=1}
    END {print n, "KMI + CRC imports checked", ARGV[2]; exit failed || !n}' \
    "$g/dl/abi_symbollist.raw" "$table" "$out/module.versions"
done
test -z "$(modinfo -F depends "$ko")"
modinfo -F vermagic "$ko"
cp test-more.h "$stage"
cc+=(-DJ10_IDLE -Wextra)
export PATH=$hostpath
for compiler in gcc clang; do
    bin="$out/test-$(basename "$compiler")"
    "$compiler" "${cc[@]}" -fsanitize=undefined -fno-sanitize-recover=all "$stage/test-query.c" -o "$bin"
    "$bin"
done
aarch64-linux-gnu-gcc "${cc[@]}" -DDEVICE_TEST -static -s "$stage/test-query.c" -o "$out/j10-camera-next-check"
file "$out/j10-camera-next-check"
(cd "$out"; sha256sum ko/j10-camera-idle.ko j10-camera-next-check > SHA256SUMS; sha256sum -c SHA256SUMS; cat SHA256SUMS)
sha256sum -c base.sha256
