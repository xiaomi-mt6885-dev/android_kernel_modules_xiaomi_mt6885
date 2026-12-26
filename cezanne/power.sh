#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
o=$(realpath "${OUT:-../out}")
v="$o/vendor"
cp kernel_device_modules-6.12/drivers/spmi/spmi-mtk-pmif-core.c "$v/drivers/spmi/"
cp kernel_device_modules-6.12/drivers/regulator/mt6315-regulator.c "$v/drivers/regulator/"
export KCONFIG_EXT_PREFIX="$v/"
for pair in spmi:spmi-mtk-pmif mfd:mtk-spmi-pmic regulator:mt6315-regulator; do
 dir="$v/drivers/${pair%:*}"
 ko="${pair#*:}.ko"
 make -s -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 LLVM_IAS=1 \
 M="$dir" DEVICE_MODULES_PATH="$v" MTK_PLATFORM=mt6885 CONFIG_CANNON_SPMI=m \
 CONFIG_CANNON_BRINGUP=y KCFLAGS=-Wno-error=missing-prototypes -j6 "$ko"
 llvm-strip --strip-debug -o "$o/ko/$ko" "$dir/$ko"
done
mkdir -p "$o/mfg"
cp cezanne/{mfg-state,pmic-clock,cez-mfg}.c "$o/mfg/"
echo 'obj-m += mfg-state.o pmic-clock.o cez-mfg.o' >"$o/mfg/Kbuild"
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 LLVM_IAS=1 M="$o/mfg" -j6 modules
for ko in mfg-state pmic-clock cez-mfg; do
 llvm-strip --strip-debug -o "$o/ko/$ko.ko" "$o/mfg/$ko.ko"
done
for ko in soc/mediatek/mtk-pmic-wrap mfd/mt6397 regulator/mt6359p-regulator; do
 llvm-strip --strip-debug -o "$o/ko/${ko##*/}.ko" "$v/drivers/$ko.ko"
done
