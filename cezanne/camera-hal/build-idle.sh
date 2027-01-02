#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
root=$(realpath "$src/../../..")
stock=${J10_STOCK:-$root/stock}/drivers/misc/mediatek/imgsensor
sensor=$stock/src/common/v1_1/imx682sunny_mipi_raw
out=$(realpath -m "${IDLE_OUT:-$root/out/j10-069/all105/camera/idle}")
dt=${IDLE_DT:-$root/out/j10-069/pd096/pack/merged.dtb}
sen=$src/../seninf
mkdir -p "$out"
python3 -B "$src/../imgsensor/imgsensor_dt.py" "$dt"
test "$(fdtget -t x "$dt" /kd_camera_hw1@1a004000 pinctrl-0)" = "$(fdtget -t x "$dt" /pinctrl/camdefault phandle)"
test -z "$(fdtget -l "$dt" /pinctrl/camdefault)"
python3 -B "$src/prepare.py" --idle "$sensor" "$out"
cc=${HOSTCC:-cc}
"$cc" -I"$stock/inc" -I"$sensor" -I"$out" -D_XIAOMI_CEZANNE_ -Wall -Werror     "$src/metadata.c" -o "$out/metadata"
"$out/metadata" > "$out/data.h"
flags=(-std=gnu11 -Wall -Wextra -Werror -O2 -I"$out" -DJ10_IDLE)
for test in "$sen/test-power.c" "$sen/test-abi.c" "$src/test-query.c" "$src/../imgsensor/test-id.c"; do
    bin=$out/$(basename "$test" .c)
    "$cc" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all "$test" -o "$bin"
    "$bin"
done
for name in sen camera; do
    test=$sen/test-abi.c
    if [[ $name = camera ]]; then test=$src/test-query.c; fi
    "${AARCH64_CC:-aarch64-linux-gnu-gcc}" "${flags[@]}" -static -s -DDEVICE_TEST         "$test" -o "$out/j10-$name-idle-check"
done
cp "$src"/{j10-camera-idle.c,j10-query.h} "$src/../imgsensor/imx682-id.h" "$sen"/j10-sen-*.h "$out/"
cp "$sen/j10-sen-enum.c" "$out/j10-sen-idle.c"
printf 'ccflags-y := -DJ10_IDLE\nobj-m += j10-camera-idle.o j10-sen-idle.o\n' > "$out/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
for mod in "$out"/j10-{sen,camera}-idle.ko; do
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
