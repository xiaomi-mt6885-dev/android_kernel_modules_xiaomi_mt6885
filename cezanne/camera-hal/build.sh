#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
root=${J10_STOCK:-$src/../../../stock}/drivers/misc/mediatek/imgsensor
sensor="$root/src/common/v1_1/imx682sunny_mipi_raw"
out=$(realpath -m "${CAMERA_ENUM_OUT:-$src/../../../out/j10-069/camera-hal079}")
mkdir -p "$out"
python3 -B "$src/prepare.py" "$sensor" "$out"
cc=${HOSTCC:-cc}
"$cc" -I"$root/inc" -I"$sensor" -I"$out" -D_XIAOMI_CEZANNE_ -Wall -Werror \
    "$src/metadata.c" -o "$out/metadata"
"$out/metadata" > "$out/data.h"
flags=(-std=gnu11 -Wall -Wextra -Werror -O2 -I"$out")
"$cc" "${flags[@]}" "$src/test-query.c" -o "$out/test-query"
"$out/test-query"
"${AARCH64_CC:-aarch64-linux-gnu-gcc}" "${flags[@]}" -static -s -DDEVICE_TEST \
    "$src/test-query.c" -o "$out/j10-camera-check"
cp "$src/j10-camera-enum.c" "$src/j10-query.h" "$src/../imgsensor/imx682-id.h" "$out/"
echo 'obj-m += j10-camera-enum.o' > "$out/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
mod=$out/j10-camera-enum.ko
llvm-strip --strip-debug "$mod"
modprobe --dump-modversions "$mod" > "$out/versions.txt"
test -s "$out/versions.txt"
for table in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR {crc[$2]=$1; next}
         crc[$2]!=$1 {print "CRC mismatch", $2, $1, crc[$2]; bad=1}
         END {exit bad+0}' "$table" "$out/versions.txt"
done
modinfo -F vermagic "$mod"
sha256sum "$mod"
