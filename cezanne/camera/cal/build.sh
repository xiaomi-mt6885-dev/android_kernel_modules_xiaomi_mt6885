#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
j=$(realpath "$src/../../../../out/j10-069")
out=$(realpath -m "${CAL_OUT:-$j/all105/camera/cal}")
dt=${CAL_DT:-$j/pd096/pack/merged.dtb}
mkdir -p "$out"
for cc in gcc clang; do
    "$cc" -std=gnu11 -fsanitize=undefined -fno-sanitize-recover=all -O2 -Wall -Wextra -Werror "$src/test.c" -o "$out/test-$cc"
    "$out/test-$cc"
done
[[ $(fdtget "$dt" / compatible) == 'xiaomi,cezanne mediatek,mt6885 '* ]]
while read -r name _ bus _ addr _ id result; do
    [[ $result == PASS ]]
    node=$(fdtget "$dt" /aliases "i2c$bus")/$name@$addr
    [[ $(fdtget "$dt" "$node" compatible) == mediatek,camera_eeprom ]]
    [[ $(fdtget "$dt" "$node" status) == okay ]]
    [[ $(fdtget -t x "$dt" "$node" reg) == "$addr" ]]
done < <("$out/test-gcc")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
cp "$src"/{cal.h,j10-cam-cal.c} "$out/"
echo 'obj-m := j10-cam-cal.o' > "$out/Kbuild"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
ko="$out/j10-cam-cal.ko"
llvm-strip --strip-debug "$ko"
modprobe --dump-modversions "$ko" > "$ko.versions"
test -s "$ko.versions"
for sv in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR {crc[$2]=$1; next}
         crc[$2]!=$1 {print "bad CRC", $2, $1, crc[$2]; bad=1}
         END {print FNR, "imports";exit bad+0}' "$sv" "$ko.versions"
done
modinfo -F vermagic "$ko"
sha256sum "$ko"
