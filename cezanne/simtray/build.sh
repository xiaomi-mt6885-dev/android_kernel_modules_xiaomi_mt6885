#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=${GKI:-$HOME/cannon/gki-6.18.39}
o=$(realpath -m "${SIMTRAY_OUT:-../../../out/j10-069/all106/simtray}")
b="$o/build"
mkdir -p "$b" "$o/ko"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out-vendor/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
name=j10-simtray
cp "$name.c" tray.h "$b/"
echo "obj-m += $name.o" > "$b/Kbuild"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$b" ARCH=arm64 LLVM=1 W=1 modules
ko="$o/ko/$name.ko"
llvm-strip --strip-debug -o "$ko" "$b/$name.ko"
modprobe --dump-modversions "$ko" > "$o/imports.txt"
for table in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk '
        FILENAME==ARGV[1] {abi[$1]=1; next}
        FILENAME==ARGV[2] {crc[$2]=$1; next}
        {n++}
        crc[$2]!=$1 || (!($2 in abi) && $2!="module_layout") {print "bad import", $2, $1, crc[$2]; failed=1}
        END {print n, "imports checked"; exit failed || !n}' "$g/dl/abi_symbollist.raw" "$table" "$o/imports.txt"
done
# Reject any extra GPIO, pin control, MMIO or IRQ imports.
awk '$2 ~ /(gpio|pinctrl|irq|iorem|writel)/ {print $2}' "$o/imports.txt" | LC_ALL=C sort > "$o/gpio-imports.txt"
diff -u - "$o/gpio-imports.txt" <<'EOF'
gpio_device_find
gpio_device_get_desc
gpio_device_to_device
gpiod_get_direction
gpiod_get_raw_value_cansleep
EOF
test -z "$(modinfo -F depends "$ko")"
modinfo -F vermagic "$ko"
modinfo -F alias "$ko" | grep 'xiaomi,simtray-status'
(cd "$o"; sha256sum ko/j10-simtray.ko > SHA256SUMS; sha256sum -c SHA256SUMS)
