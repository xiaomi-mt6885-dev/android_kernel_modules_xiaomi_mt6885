#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Independent CCCI build. This does not enable the modem or install drivers.
set -euo pipefail
cd "$(dirname "$0")/.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
src=$(realpath kernel_device_modules-6.12)
o=$(realpath -m "${MD_OUT:-../out/md066}")
m=$o/drivers/misc/mediatek
mkdir -p "$m" "$o/ko"
for name in ccci_util eccci ccmni; do
    mkdir -p "$m/$name"
    rsync -a "$src/drivers/misc/mediatek/$name/" "$m/$name/"
done
cp cezanne/j10-auxadc.c cezanne/md-{lk,power}.c "$m/"
echo 'obj-m += j10-auxadc.o md-lk.o md-power.o ccci_util/ ccmni/ eccci/' > "$m/Kbuild"
make -s -C "$g/common" O="$g/out" M="$m" ARCH=arm64 LLVM=1 LLVM_IAS=1 \
    DEVICE_MODULES_PATH="$src" CONFIG_MTK_ECCCI_DRIVER=m CONFIG_MTK_NET_CCMNI=m \
    CANNON_ECCCI_KBUILD=1 CANNON_CCMNI_GKI=1 \
    KCFLAGS=-Wno-error -j6 modules
for mod in j10-auxadc md-lk md-power ccci_util/ccci_util_lib ccmni/ccmni eccci/ccci_{auxadc,md_all,ccif,dpmaif}; do
    llvm-strip --strip-debug -o "$o/ko/${mod##*/}.ko" "$m/$mod.ko"
done
