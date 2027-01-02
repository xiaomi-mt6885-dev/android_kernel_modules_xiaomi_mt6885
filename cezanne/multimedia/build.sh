#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
root=$(realpath "$src/../../..")
g=${GKI:-$HOME/cannon/gki-6.18.39}
j=$root/out/j10-069
out=$(realpath -m "${JPEG_OUT:-$j/all105/camera/jpeg}")
dt=${JPEG_DT:-$j/pd096/pack/merged.dtb}
live=${STOCK_DT:-$root/backups/live.dtb}
orig=$g/common/drivers/media/platform/mediatek/jpeg
stock=$root/stock/drivers/media/platform/mtk-jpeg
mkdir -p "$out"
cp "$orig"/*.[ch] "$out/"
sed 's/^obj-$(CONFIG_VIDEO_MEDIATEK_JPEG)/obj-m/' "$orig/Makefile" > "$out/Kbuild"
patch -s --batch -F0 -p1 -d "$out" < "$src/mt6885-jpeg.patch"
python3 -B "$src/check.py" "$stock" "$out" "$live" "$dt"
tmp=$(mktemp -d "$out/dt.XXXXXXXX")
cp "$dt" "$tmp/bad.dtb"
fdtput -t x "$tmp/bad.dtb" /jpgenc@17830000 port-id e7 e8 e9 ea
if python3 -B "$src/check.py" "$stock" "$out" "$live" "$tmp/bad.dtb" >"$tmp/log" 2>&1; then
    echo "accepted cross-wired ports" >&2
    exit 1
fi
grep -q 'ValueError: /jpgenc@17830000 port-id' "$tmp/log"
echo "JPEG cross-wired ports rejected"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
modinfo -F alias "$out/mtk_jpeg.ko" | grep -F 'Cmediatek,jpgenc'
for ko in "$out"/{mtk-jpeg-enc-hw,mtk-jpeg-dec-hw,mtk_jpeg}.ko; do
    llvm-strip --strip-debug "$ko"
    modprobe --dump-modversions "$ko" > "$ko.versions"
    test -s "$ko.versions"
    for sv in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
        awk 'NR==FNR {crc[$2]=$1; next}
             crc[$2]!=$1 {print "bad CRC", $2, $1, crc[$2]; bad=1}
             END {print FNR, "imports";exit bad+0}' <(cat "$sv" "$out/Module.symvers") "$ko.versions"
    done
    modinfo -F vermagic "$ko"
    sha256sum "$ko"
done
