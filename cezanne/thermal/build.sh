#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
o=$(realpath -m "${BOARD_TEMP_OUT:-../out/board-temp}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build"
cp cezanne/thermal/{j10-ntc.h,j10-charger-temp.h,j10-board-temp.c} "$o/build/"
echo 'obj-m += j10-board-temp.o' > "$o/build/Kbuild"
make -s -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 M="$o/build" modules
llvm-strip --strip-debug -o "$o/j10-board-temp.ko" "$o/build/j10-board-temp.ko"
cd "$o"
modprobe --dump-modversions j10-board-temp.ko > imports.txt
for table in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR { crc[$2]=$1; next }
        {n++}
        crc[$2]!=$1 {print "CRC mismatch", $2; bad=1}
        END {print n, "imports checked"; exit bad || !n}' "$table" imports.txt
done
sha256sum j10-board-temp.ko > SHA256SUMS
sha256sum -c SHA256SUMS
