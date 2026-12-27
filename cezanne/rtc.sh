#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
o=$(realpath "${OUT:-../out}")
v="$o/vendor"
mkdir -p "$o/rtc"
cp kernel_device_modules-6.12/drivers/rtc/rtc-mt6397.c "$o/rtc/"
echo 'obj-m += rtc-mt6397.o' > "$o/rtc/Kbuild"
make -s -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 LLVM_IAS=1 M="$o/rtc" KBUILD_EXTRA_SYMBOLS="$v/Module.symvers" KCFLAGS="-Wno-error=missing-prototypes -include $v/include/linux/mfd/mt6358/registers.h -include $v/include/linux/mfd/mt6359p/registers.h -I$v/include -include $v/include/linux/mfd/mt6397/rtc.h" -j4 modules
llvm-strip --strip-debug -o "$o/ko/rtc-mt6397.ko" "$o/rtc/rtc-mt6397.ko"
