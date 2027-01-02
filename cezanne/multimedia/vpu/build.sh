#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
root=$(realpath "$src/../../../..")
stock=${J10_STOCK:-$root/stock}
out=$(realpath -m "${VPU_OUT:-$root/out/j10-069/all105/camera/vpu}")
dt=${VPU_DT:-$root/out/j10-069/all105/read104.dtb}
mkdir -p "$out"
cd "$src"
grep -Eq '^#define VPU_IMG_PRELOAD[[:space:]]+\(1\)' "$stock/drivers/misc/mediatek/apusys/vpu/mt6885/vpu_cfg.h"
python3 -B verify.py "${STOCK_DT:-$root/backups/live.dtb}" "$dt" "$out/layout.bin"
flags=(-std=gnu11 -Wall -Wextra -Werror -O2 -pthread)
for cc in gcc clang; do
    "$cc" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all test-vpu.c -o "$out/test-vpu-$cc"
    "$out/test-vpu-$cc" < "$out/layout.bin"
done
"${AARCH64_CC:-aarch64-linux-gnu-gcc}" "${flags[@]}" -static -s -DDEVICE_TEST test-vpu.c -o "$out/j10-vpu-dir-check"
cp vpu.h j10-vpu-dir.c "$out/"
echo 'obj-m := j10-vpu-dir.o' > "$out/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
for mod in "$out"/j10-vpu-dir.ko; do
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
