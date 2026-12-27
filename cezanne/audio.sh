#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
o=$(realpath "${OUT:-../out}")
v="$o/vendor"
a="$o/audio"
mkdir -p "$a"/{cirrus,codecs,mt6885} "$o/ko"
build() {
 make -s -C "$g/common" O="$g/out-vendor" M="$a/$1" ARCH=arm64 LLVM=1 LLVM_IAS=1 \
  DEVICE_MODULES_PATH="$v" MTK_PLATFORM=mt6885 KCFLAGS=-Wno-error=missing-prototypes \
  KBUILD_EXTRA_SYMBOLS="$2" CONFIG_SND_SOC_MT6885=m CONFIG_SND_SOC_MT6885_MT6359P=m -j8 modules
}
cp "$g/common/drivers/firmware/cirrus/"cs_dsp.{c,h} "$a/cirrus/"
echo 'obj-m += cs_dsp.o' > "$a/cirrus/Makefile"
build cirrus ""
cp "$g/common/sound/soc/codecs/"{cs35l41.c,cs35l41.h,cs35l41-i2c.c,cs35l41-lib.c,wm_adsp.c,wm_adsp.h} "$a/codecs/"
cat > "$a/codecs/Makefile" <<'KBUILD'
obj-m += snd-soc-cs35l41.o snd-soc-cs35l41-lib.o snd-soc-cs35l41-i2c.o snd-soc-wm-adsp.o
snd-soc-cs35l41-y := cs35l41.o
snd-soc-cs35l41-lib-y := cs35l41-lib.o
snd-soc-cs35l41-i2c-y := cs35l41-i2c.o
snd-soc-wm-adsp-y := wm_adsp.o
KBUILD
build codecs "$a/cirrus/Module.symvers"
for f in "$a"/{cirrus,codecs}/*.ko; do llvm-strip --strip-debug -o "$o/ko/${f##*/}" "$f"; done
for ko in drivers/nvmem/nvmem-mt635x-efuse sound/soc/codecs/snd-soc-mt6359; do
 llvm-strip --strip-debug -o "$o/ko/${ko##*/}.ko" "$v/$ko.ko"
done
