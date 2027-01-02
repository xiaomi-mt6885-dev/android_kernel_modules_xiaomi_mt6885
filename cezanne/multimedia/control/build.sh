#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
root=$(realpath "$src/../../../..")
stock=${J10_STOCK:-$root/stock}
out=$(realpath -m "${CONTROL_OUT:-$root/out/j10-069/all105/camera/control}")
dt=${CONTROL_DT:-$root/out/j10-069/all105/read104.dtb}
mkdir -p "$out"
cd "$src"
grep -Eq '^#define SHARE_BUF_SIZE[[:space:]]+80$' "$stock/include/uapi/linux/mtk_vcu_controls.h"
test "$(fdtget -t s "$dt" /vcu@16000000 compatible)" = mediatek-vcu
test "$(fdtget -t u "$dt" /vcu@16000000 mediatek,vcuid)" = 0
flags=(-std=gnu11 -Wall -Wextra -Werror -O2 -pthread)
for cc in gcc clang; do
    "$cc" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all test-vcu.c -o "$out/test-vcu-$cc"
    "$out/test-vcu-$cc"
done
"${AARCH64_CC:-aarch64-linux-gnu-gcc}" "${flags[@]}" -static -s -DDEVICE_TEST test-vcu.c -o "$out/j10-vcu-ipi-check"
cp vcu.h j10-vcu-ipi.c "$out/"
echo 'obj-m := j10-vcu-ipi.o' > "$out/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
for mod in "$out"/j10-vcu-ipi.ko; do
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
