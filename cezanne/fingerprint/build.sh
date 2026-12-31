#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
v=$(realpath kernel_device_modules-6.12)
wd=$(realpath cezanne/fingerprint)
out=$(realpath -m "${OUT:-../out}")
o=$out/fp068
b=$o/build
tee=$o/isee
mkdir -p "$b" "$o/ko" "$tee"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
sha256sum -c "$wd/sources.sha256"
cp -r "$v/drivers/tee/teei/400/." "$tee/"
cp "$wd/tee-select.h" "$tee/tz_driver/"
patch -d "$tee" --batch --fuzz=0 -p1 < "$wd/tee-select.patch"
echo "subdir-ccflags-y += -DCONFIG_MICROTRUST_TEE_SUPPORT_MODULE=1 -DCONFIG_MICROTRUST_TZ_DRIVER_MODULE=1 -DCONFIG_MICROTRUST_VFS_DRIVER_MODULE=1 -DCONFIG_MICROTRUST_KEYMASTER_DRIVER_MODULE=1 -DCONFIG_MICROTRUST_FP_DRIVER_MODULE=1 -DCONFIG_MICROTRUST_TZ_LOG=1" >> "$tee/Makefile"
make -s -j4 -C "$g/common" O="$g/out" M="$tee" ARCH=arm64 LLVM=1 LLVM_IAS=1 modules
llvm-strip --strip-debug -o "$o/ko/isee.ko" "$tee/isee.ko"
if [[ "${1:-}" = --tee-only ]]; then exit 0; fi
cp "$wd/j10-goodix.c" "$wd/goodix-abi.h" "$tee/tz_driver/include/teei_fp.h" "$b/"
cp "$v/drivers/gpu/drm/mediatek/mediatek_v2/mtk_disp_notify.h" "$b/"
echo 'obj-m += j10-goodix.o' > "$b/Kbuild"
awk '$2 ~ /^mtk_disp_notifier_(un)?register$/' "$out/vendor/Module.symvers" > "$o/disp.symvers"
test "$(wc -l < "$o/disp.symvers")" = 2
make -s -C "$g/common" O="$g/out" M="$b" ARCH=arm64 LLVM=1 W=1 \
    KBUILD_EXTRA_SYMBOLS="$tee/Module.symvers $o/disp.symvers" modules
llvm-strip --strip-debug -o "$o/ko/j10-goodix.ko" "$b/j10-goodix.ko"
cat "$g/out/Module.symvers" "$tee/Module.symvers" "$o/disp.symvers" > "$o/all.symvers"
for name in isee j10-goodix; do
    ko=$o/ko/$name.ko
    modprobe --dump-modversions "$ko" | awk '
        NR==FNR {crc[$2]=$1; next}
        {n++}
        crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
        END {print n, "symbols checked"; exit failed || !n}' "$o/all.symvers" -
    echo "$name $(modinfo -F vermagic "$ko") depends=$(modinfo -F depends "$ko")"
done
( cd "$o"; sha256sum ko/{isee,j10-goodix}.ko > SHA256SUMS; sha256sum -c SHA256SUMS )
