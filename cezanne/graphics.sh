#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
o=$(realpath -m "${OUT:-../out}")
v="$o/vendor"
mkdir -p "$v"
rsync -a kernel_device_modules-6.12/ "$v/"
export KCONFIG_EXT_PREFIX="$v/"
make -s -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 LLVM_IAS=1 \
 M="$v" DEVICE_MODULES_PATH="$v" MTK_PLATFORM=mt6885 \
 CONFIG_KEYBOARD_MTK_KPD=m CONFIG_PINCTRL_MT6885=m CONFIG_MALI_PLATFORM_NAME=mt6885 CONFIG_DRM_PANEL_CEZANNE=m \
 KBUILD_EXTRA_SYMBOLS="$g/modules/gki-ko/ack-helpers/Module.symvers" \
 KCFLAGS=-Wno-error -j10 -k modules
