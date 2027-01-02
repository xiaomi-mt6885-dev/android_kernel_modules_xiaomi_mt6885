#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=$HOME/cannon/gki-6.18.39
root=$(realpath ../../../..)
j="$root/out/j10-069"
out="$j/all106/seninf"
stage="$out/build"
lib="$j/camera-hal079/stock/lib64/libcam.halsensor.so"
mkdir -p "$stage" "$out/ko"
sha256sum -c base.sha256
echo "02e22c8870d0f585f9378c59cd7b73fc269c93a7e027ccfe23ee3c8acf947851  $lib" | sha256sum -c -
python3 -B check.py "$j/all105/sco-lk/merged.dtb" "$lib" "$root/stock"
cp ../j10-sen-{enum.c,*.h} "$stage"
patch -s -F0 -p0 -d "$stage" < rx.patch
cp rx*.h "$stage"
cp "$stage/j10-sen-enum.c" "$stage/j10-sen-rx.c"
printf 'ccflags-y := -DJ10_IDLE\nobj-m += j10-sen-rx.o\n' > "$stage/Kbuild"

flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -I"$stage")
for cc in gcc clang; do
  for test in ../test-power.c ../test-abi.c test.c; do
    bin="$out/$(basename "$test" .c)-$cc"
    "$cc" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all "$test" -o "$bin"
    "$bin"
  done
done
aarch64-linux-gnu-gcc "${flags[@]}" -static -s rx-check.c -o "$out/j10-sen-rx-check"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out-vendor/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$stage" ARCH=arm64 LLVM=1 modules
ko="$out/ko/j10-sen-rx.ko"
llvm-strip --strip-debug -o "$ko" "$stage/j10-sen-rx.ko"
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
file "$out/j10-sen-rx-check"
(cd "$out"; sha256sum ko/j10-sen-rx.ko j10-sen-rx-check > SHA256SUMS; sha256sum -c SHA256SUMS)
sha256sum -c base.sha256
