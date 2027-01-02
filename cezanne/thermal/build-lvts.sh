#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${LVTS_OUT:-../out/j10-lvts}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build"
cp cezanne/thermal/j10-lvts.[ch] "$o/build/"
echo 'obj-m += j10-lvts.o' > "$o/build/Kbuild"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$o/build" ARCH=arm64 LLVM=1 W=1 modules
cd "$o"
llvm-strip --strip-debug -o j10-lvts.ko build/j10-lvts.ko
llvm-nm -u j10-lvts.ko | awk '{print $NF}' | LC_ALL=C sort > imports
if grep -Fvx -f "$g/out/abi_symbollist.raw" imports ||
    grep -E 'regmap_(raw_)?write|regmap_update_bits|write_mmio|clk_prepare|request.*irq|arm_smccc' imports; then
    exit 1
fi
test -z "$(modinfo -F alias j10-lvts.ko)"
modprobe --dump-modversions j10-lvts.ko > versions
for table in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR { crc[$2]=$1; next }
        {n++}
        crc[$2]!=$1 {print "CRC mismatch", $2; bad=1}
        END {print n, "imports checked"; exit bad || !n}' "$table" versions
done
sha256sum j10-lvts.ko > SHA256SUMS
sha256sum -c SHA256SUMS
