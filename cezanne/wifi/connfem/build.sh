#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Isolated Cezanne ConnFEM build, without staging the rest of ConnV2.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(realpath "$here/../../..")
g=$(realpath "${GKI:-$HOME/cannon/gki-6.18.39}")
x=${XAGA:-$HOME/xaga/xaga-6.12-kernel}
src=$x/vendor/mediatek/kernel_modules/connectivity/connfem
rev=c56c40f5da138514b29eb07aef915aeff27a8594
out=$(realpath -m "${CONNFEM_OUT:-$root/../out/j10-069/bringup090/connfem}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$out"
stage=$(mktemp -d "$out/build.XXXXXXXX")
cd "$stage"
git -C "$src" archive "$rev" -- . | tar -xf -
patch --batch --fuzz=0 -p1 < "$here/j10.patch"
make -s -j"${JOBS:-4}" -C "$g/common" O="$g/out-vendor" M="$stage" \
    KO_CODE_PATH="$stage" TARGET_BUILD_VARIANT=user ARCH=arm64 LLVM=1 \
    KCFLAGS="-ffile-prefix-map=$stage=connfem" modules
llvm-strip --strip-debug connfem.ko
test "$(modinfo -F name connfem.ko)" = connfem
test -z "$(modinfo -F depends connfem.ko)"
test "$(modinfo -F vermagic connfem.ko | cut -d' ' -f1)" = "$(cat "$g/out/include/config/kernel.release")"
modinfo -F parmtype connfem.ko | grep -Fx 'registration_only:bool'
for dir in out out-vendor; do
    modprobe --dump-modversions connfem.ko | awk '
        NR == FNR { crc[$2]=$1; next }
        { ++n }
        crc[$2] != $1 {print "CRC error", $2, $1, crc[$2]; failed=1}
        END {if (!n || failed) exit 1; print n, "validated imports", ARGV[1]}' "$g/$dir/Module.symvers" -
done
bash "$here/test.sh" "$stage"
cp connfem.ko Module.symvers "$out/"
cd "$out"
sha256sum connfem.ko > SHA256SUMS
sha256sum -c SHA256SUMS
printf 'Staged source %s\nModule %s/connfem.ko\n' "$stage" "$out"
