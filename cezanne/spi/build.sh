#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
v=$(realpath kernel_device_modules-6.12)
wd=$(realpath cezanne/spi)
o=$(realpath -m "${OUT:-../out}/spi067")
b=$o/build
mkdir -p "$b" "$o/ko"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
cp "$g/common/drivers/spi/spi-mt65xx.c" "$b/j10-spi1.c"
cp "$v/drivers/regulator/mt6360-regulator.c" "$b/"
cp "$wd/j10-spi-clock.h" "$wd/j10-fp-check.c" "$b/"
( cd "$b" && sha256sum -c "$wd/sources.sha256" )
patch -d "$b" -p1 --fuzz=0 --batch < "$wd/j10.patch"
echo 'obj-m += j10-spi1.o j10-fp-check.o mt6360-regulator.o' > "$b/Kbuild"
make -s -j3 -C "$g/common" O="$g/out" M="$b" ARCH=arm64 LLVM=1 \
    KCFLAGS="-I$v/include" modules
for mod in j10-spi1 j10-fp-check mt6360-regulator; do
    llvm-strip --strip-debug -o "$o/ko/$mod.ko" "$b/$mod.ko"
    modprobe --dump-modversions "$o/ko/$mod.ko" | awk '
      NR==FNR {crc[$2]=$1; next}
      crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
      END {exit failed+0}' "$g/out/Module.symvers" -
    printf '%s %s\n' "$mod" "$(modinfo -F vermagic "$o/ko/$mod.ko")"
done
