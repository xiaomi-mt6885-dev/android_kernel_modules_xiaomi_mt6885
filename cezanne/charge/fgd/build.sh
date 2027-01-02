#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=$(realpath "$GKI")
out=$(realpath -m "$FGD_OUT")
src=$(realpath ../../../kernel_device_modules-6.12)
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
m="$out/build"
dir=drivers/power/supply
mkdir -p "$m/$dir"
cp j10-fgd.[ch] "$m/"
cp "$src/$dir/"*.[ch] "$m/$dir/"
# Compile exactly the J10 composite gauge target. No charger policy replacement.
sed -n '/^mt6359p-battery-y :=/,/[^\\]$/p' "$src/$dir/Makefile" > "$m/$dir/Makefile"
echo 'obj-m += mt6359p-battery.o' >> "$m/$dir/Makefile"
cat > "$m/Kbuild" <<'KBUILD'
LINUXINCLUDE := -I$(DEVICE_MODULES_PATH)/include -I$(DEVICE_MODULES_PATH)/include/uapi $(LINUXINCLUDE)
ccflags-y += -I$(src)/drivers/power/supply
obj-y += drivers/power/supply/
obj-m += j10-fgd.o
KBUILD
export KCONFIG_EXT_PREFIX="$src/"
make -s -j4 -C "$g/common" ARCH=arm64 LLVM=1 O="$g/out-vendor" M="$m" \
    DEVICE_MODULES_PATH="$src" MTK_PLATFORM=mt6885 KCFLAGS=-Wno-error=missing-prototypes modules
cd "$out"
llvm-strip --strip-debug -o mt6359p-battery.ko "$m/$dir/mt6359p-battery.ko"
llvm-strip --strip-debug -o j10-fgd.ko "$m/j10-fgd.ko"
modprobe --show-exports ./mt6359p-battery.ko > exports
grep -w 'j10_gauge_read' exports
modprobe --dump-modversions ./j10-fgd.ko > imports
grep -w 'j10_gauge_read' imports
modprobe --dump-modversions ./mt6359p-battery.ko > battery.imports
for table in "$g"/{out,out-vendor}/Module.symvers; do
    awk 'FILENAME==ARGV[1] { if ($3=="vmlinux") v[$2]=$1; next }
         FILENAME==ARGV[2] { if ($2=="j10_gauge_read" && !($2 in v)) v[$2]=$1; next }
         { n++; if (v[$2] != $1) { print "CRC mismatch", $2; bad=1 } }
         END { if (!n || bad) exit 1; print n, "combined imports match" }' "$table" exports imports battery.imports
done
awk 'NR==FNR { k[$1]=1; next }
     !($2 in k) && $2 != "module_layout" && $2 != "j10_gauge_read" { print "Not in KMI:", $2; bad=1 }
     END {exit bad}' "$g/out/abi_symbollist.raw" imports battery.imports
sha256sum mt6359p-battery.ko j10-fgd.ko > SHA256SUMS
sha256sum -c SHA256SUMS
