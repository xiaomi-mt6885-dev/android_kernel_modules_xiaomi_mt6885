#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
root=$(realpath "$src/../../../..")
stock=${J10_STOCK:-$root/stock}/drivers/misc/mediatek/imgsensor
out=$(realpath -m "${AUX_OUT:-$root/out/j10-069/all105/camera/aux}")
dt=${AUX_DT:-$root/out/j10-069/pd096/pack/merged.dtb}
mkdir -p "$out"
python3 -B "$src/verify.py" "$dt"
python3 -B "$src/prepare.py" "$stock" "$out"
cp "$src"/{aux.h,j10-cam-aux.c} "$src/../j10-query.h" "$out/"
flags=(-std=gnu11 -Wall -Wextra -Werror -O2 -I"$out")
for cc in gcc clang; do
    "$cc" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all "$src/test.c" -o "$out/test-$cc"
    "$out/test-$cc"
done
"${AARCH64_CC:-aarch64-linux-gnu-gcc}" "${flags[@]}" -static -s -DDEVICE_TEST "$src/test.c" -o "$out/j10-aux-camera-check"
echo 'obj-m := j10-cam-aux.o' > "$out/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
mod=$out/j10-cam-aux.ko
llvm-strip --strip-debug "$mod"
modprobe --dump-modversions "$mod" > "$mod.versions"
test -s "$mod.versions"
for table in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR {crc[$2]=$1; next}
         crc[$2]!=$1 {print "CRC mismatch", $2, $1, crc[$2]; bad=1}
         END {print FNR, "imports"; exit bad+0}' "$table" "$mod.versions"
done
modinfo -F vermagic "$mod"
sha256sum "$mod"
