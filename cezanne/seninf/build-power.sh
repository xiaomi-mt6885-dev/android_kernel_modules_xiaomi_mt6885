#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
out=$(realpath -m "${SENINF_OUT:-$src/../../../out/j10-069/seninf086}")
mkdir -p "$out"
flags=(-std=gnu11 -Wall -Wextra -Werror -O2)
"${HOSTCC:-cc}" "${flags[@]}" "$src/test-power.c" -o "$out/test-power"
"$out/test-power"
cp "$src"/j10-sen-{hw.h,power.h,test.c} "$out/"
echo 'obj-m += j10-sen-test.o' > "$out/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
mod="$out"/j10-sen-test.ko
llvm-strip --strip-debug "$mod"
modprobe --dump-modversions "$mod" > "$mod.versions"
test -s "$mod.versions"
for table in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR {crc[$2]=$1; next}
         crc[$2]!=$1 {print "CRC mismatch", $2, $1, crc[$2]; bad=1}
         END {exit bad+0}' "$table" "$mod.versions"
done
modinfo -F vermagic "$mod"
sha256sum "$mod"
