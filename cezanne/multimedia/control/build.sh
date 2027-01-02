#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
root=$(realpath "$src/../../../..")
stock=${J10_STOCK:-$root/stock}
out=$(realpath -m "${CONTROL_OUT:-$root/out/j10-069/all106/multimedia/control}")
dt=${CONTROL_DT:-$root/out/j10-069/all105/sco-lk/merged.dtb}
mkdir -p "$out"
cd "$src"
grep -Eq '^#define SHARE_BUF_SIZE[[:space:]]+80$' "$stock/include/uapi/linux/mtk_vcu_controls.h"
test "$(fdtget -t s "$dt" /vcu@16000000 compatible)" = mediatek-vcu
test "$(fdtget -t u "$dt" /vcu@16000000 mediatek,vcuid)" = 0
vcodec="$stock/drivers/media/platform/mtk-vcodec"
vcu="$stock/drivers/media/platform/mtk-vcu/mtk_vcu.c"
grep -Eq '^#define VCU_SHMEM_SIZE[[:space:]]+0x80000$' "$vcu"
grep -Eq '^#define MAP_SHMEM_ALLOC_BASE[[:space:]]+0x80000000UL$' "$vcu"
grep -Eq '^#define MAP_SHMEM_COMMIT_BASE[[:space:]]+0x88000000UL$' "$vcu"
test "$(fdtget -t s "$dt" /vdec@16000000 compatible)" = mediatek,mt6885-vcodec-dec
test "$(fdtget -t s "$dt" /venc@17000000 compatible)" = mediatek,mt6885-vcodec-enc
flags=(-std=gnu11 -Wall -Wextra -Werror -O2 -pthread)
for cc in gcc clang; do
    "$cc" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all test-vcu.c -o "$out/test-vcu-$cc"
    "$out/test-vcu-$cc"
    for codec in DEC ENC; do
        "$cc" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all \
            -DCONFIG_64BIT -D"STOCK_$codec" -I"$vcodec" test-query.c -o "$out/test-query-$codec-$cc"
        "$out/test-query-$codec-$cc"
    done
done
for codec in DEC ENC; do
    "${AARCH64_CC:-aarch64-linux-gnu-gcc}" "${flags[@]}" -DCONFIG_64BIT -D"STOCK_$codec" \
        -I"$vcodec" -fsyntax-only test-query.c
done
echo "PASS ARM64 stock VDEC and VENC header layouts"
"${AARCH64_CC:-aarch64-linux-gnu-gcc}" "${flags[@]}" -static -s -DDEVICE_TEST test-vcu.c -o "$out/j10-vcu-ipi-check"
cp vcu.h query.h j10-vcu-ipi.c "$out/"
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
    awk 'NR==FNR {abi[$1]=1; next}
         !($2 in abi) && $2!="module_layout" {print "not in KMI", $2; bad=1}
         END {exit bad+0}' "$g/dl/abi_symbollist.raw" "$mod.versions"
    test -z "$(modinfo -F depends "$mod")"
    modinfo -F vermagic "$mod"
    sha256sum "$mod"
done
(cd "$out"; sha256sum j10-vcu-ipi.ko j10-vcu-ipi-check > SHA256SUMS; sha256sum -c SHA256SUMS)
