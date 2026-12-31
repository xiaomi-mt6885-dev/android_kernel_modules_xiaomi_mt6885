#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
o=$(realpath -m "${CAMERA_OUT:-$src/../../../out/audit068/fan53870}")
mkdir -p "$o"
"${HOSTCC:-cc}" -std=c11 -Wall -Wextra -Werror -O2 "$src/voltage-test.c" -o "$o/voltage-test"
"$o/voltage-test"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
cp "$src/cez-fan53870.c" "$src/fan53870-voltage.h" "$o/"
echo 'obj-m += cez-fan53870.o' > "$o/Kbuild"
make -s -C "$g/common" O="$g/out-vendor" M="$o" ARCH=arm64 LLVM=1 modules
mod=$o/cez-fan53870.ko
llvm-strip --strip-debug "$mod"
modprobe --dump-modversions "$mod" | awk '
 NR==FNR {crc[$2]=$1; next}
 crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; bad=1}
 END {exit bad+0}' "$g/out-vendor/Module.symvers" -
modinfo -F vermagic "$mod"
sha256sum "$mod"
