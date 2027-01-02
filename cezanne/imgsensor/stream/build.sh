#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
root=$(realpath "$src/../../../..")
stock=${J10_STOCK:-$root/stock}
out=$(realpath -m "${STREAM_OUT:-$root/out/j10-069/all105/camera/stream}")
dt=${STREAM_DT:-$root/out/j10-069/all105/read104.dtb}
mkdir -p "$out"
cd "$src"
python3 -B ../imgsensor_dt.py "$dt"
driver="$stock/drivers/misc/mediatek/imgsensor/src/common/v1_1/imx682sunny_mipi_raw/imx682sunnymipiraw_Sensor.c"
python3 -B prepare.py "$driver" "$out"
tmp=$(mktemp -d "$out/reject.XXXXXXXX")
sed 's/#define DPHY_2LANE 0/#define DPHY_2LANE 1/' "$driver" > "$tmp/bad.c"
if python3 -B prepare.py "$tmp/bad.c" "$tmp" > "$tmp/log" 2>&1; then
    echo 'unexpectedly accepted a D-PHY table' >&2
    exit 1
fi
grep -q 'ValueError: #define DPHY_2LANE 0' "$tmp/log"
echo 'D-PHY table rejected'
flags=(-std=gnu11 -Wall -Wextra -Werror -O2 -I"$out")
for cc in gcc clang; do
    "$cc" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all test.c -o "$out/test-$cc"
    "$out/test-$cc"
done
cp preview.h j10-imx682-stream.c "$out/"
echo 'obj-m := j10-imx682-stream.o' > "$out/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
for mod in "$out"/j10-imx682-stream.ko; do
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
done
