#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=$HOME/cannon/gki-6.18.39
base=$(realpath ../../../out/j10-069/all105/sco-lk)
out=$(realpath -m ../../../out/j10-069/all106/accdet)
stage="$out/build"
name=j10-fsa4480
mkdir -p "$stage" "$out/ko"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out-vendor/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
python3 bench_dt.py "$base/merged.dtb" "$out/bench.dtb"
python3 ../typec-audio/check_board.py "$base/merged.dtb" "$base/graphics.load" "$out/bench.load"
cp "../peripherals/$name.c" "$stage/"
patch -s -F0 -d "$stage" -p0 < ../typec-audio/fsa.patch
echo "e5a87714dad4069dae83a7b3ecd1f494f03967b8f86394d9e8b11910a9b66f96  $stage/$name.c" | sha256sum -c -
patch -s -F0 -d "$stage" -p0 < accdet.patch
cp accdet.h accdet-state.h "$stage/"
echo "obj-m += $name.o" > "$stage/Kbuild"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$stage" ARCH=arm64 LLVM=1 modules
ko="$out/ko/$name.ko"
llvm-strip --strip-debug -o "$ko" "$stage/$name.ko"
for table in "$g/out/Module.symvers" "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
  modprobe --dump-modversions "$ko" | awk '
    FILENAME==ARGV[1] {abi[$1]=1; next}
    FILENAME==ARGV[2] {crc[$2]=$1; next}
    {n++}
    crc[$2]!=$1 || (!($2 in abi) && $2!="module_layout") {print "bad import", $2, $1, crc[$2]; failed=1}
    END {print n, "KMI + CRC imports checked", ARGV[2]; exit failed || !n}' "$g/dl/abi_symbollist.raw" "$table" -
done
test -z "$(modinfo -F depends "$ko")"
modinfo -F vermagic "$ko"
(cd "$out"; sha256sum ko/j10-fsa4480.ko bench.load bench.dtb > SHA256SUMS; sha256sum -c SHA256SUMS)
