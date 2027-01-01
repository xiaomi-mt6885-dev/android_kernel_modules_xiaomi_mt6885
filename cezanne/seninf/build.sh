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
"${HOSTCC:-cc}" "${flags[@]}" "$src/test-abi.c" -o "$out/test-abi"
"$out/test-abi"
"${AARCH64_CC:-aarch64-linux-gnu-gcc}" "${flags[@]}" -static -s -DDEVICE_TEST \
    "$src/test-abi.c" -o "$out/j10-sen-check"
if [[ -n ${ANDROID_SYSROOT:-} ]]; then
    lib=$ANDROID_SYSROOT/usr/lib/aarch64-linux-android/31
    "${ANDROID_CC:-clang}" --target=aarch64-linux-android31 --sysroot="$ANDROID_SYSROOT" \
        -fPIE -fuse-ld=lld -nostdlib -pie "${flags[@]}" "$lib/crtbegin_dynamic.o" \
        "$src/hal-query.c" -L"$lib" -ldl -lc "$lib/crtend_android.o" -o "$out/j10-sen-hal"
fi
cp "$src"/j10-sen-*.{c,h} "$out/"
cp "$src/check-hal.sh" "$out/"
echo 'obj-m += j10-sen-test.o j10-sen-enum.o' > "$out/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 modules
for mod in "$out"/j10-sen-{test,enum}.ko; do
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
done
