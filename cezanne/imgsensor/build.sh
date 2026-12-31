#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
out=$(realpath -m "${IMGSENSOR_OUT:-$src/../../../out/j10-069/imgsensor078}")
mkdir -p "$out"
"${HOSTCC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror "$src/test-id.c" -o "$out/test-id"
"$out/test-id"
if [[ -n "${IMGSENSOR_DTB:-}" ]]; then
    python3 -B "$src/imgsensor_dt.py" "$IMGSENSOR_DTB"
fi
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
cp "$src/j10-imx682.c" "$src/imx682-id.h" "$out/"
echo 'obj-m += j10-imx682.o' > "$out/Kbuild"
make -s -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
mod=$out/j10-imx682.ko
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
