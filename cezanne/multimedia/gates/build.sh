#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
root=$(realpath "$src/../../../..")
stock=${J10_STOCK:-$root/stock}
out=$(realpath -m "${GATES_OUT:-$root/out/j10-069/all105/camera/gates}")
dt=${GATES_DT:-$root/out/j10-069/all105/read104.dtb}
mkdir -p "$out"
cd "$src"
python3 -B prepare.py "$stock" "${STOCK_DT:-$root/backups/live.dtb}" "$dt" "$out"
tmp=$(mktemp -d "$out/reject.XXXXXXXX")
cp "$dt" "$tmp/bad.dtb"
cam=$(fdtget -t u "$dt" /camsys@1a000000 phandle)
fdtput -t u "$tmp/bad.dtb" /seninf_top@1a004000 clocks "$cam" 2
if python3 -B prepare.py "$stock" "${STOCK_DT:-$root/backups/live.dtb}" "$tmp/bad.dtb" "$tmp" > "$tmp/log" 2>&1; then
    echo 'incorrectly accepted nonexistent CAM ID 2' >&2
    exit 1
fi
grep -q 'unsupported provider .* id 2' "$tmp/log"
echo 'missing CAM ID 2 rejected'
flags=(-std=gnu11 -Wall -Wextra -Werror -O2 -I"$out")
for cc in gcc clang; do
    "$cc" "${flags[@]}" -fsanitize=undefined -fno-sanitize-recover=all test.c -o "$out/test-$cc"
    "$out/test-$cc"
done
cp gate.h j10-media-gates.c "$out/"
echo 'obj-m := j10-media-gates.o' > "$out/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
for mod in "$out"/j10-media-gates.ko; do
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
