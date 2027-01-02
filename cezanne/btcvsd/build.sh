#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=${GKI:-$HOME/cannon/gki-6.18.39}
o=$(realpath -m "${BTCVSD_OUT:-../../../out/j10-069/all105/btcvsd}")
v=$(realpath "${VENDOR:-../../../out/vendor}")
stock=$(realpath "${AUDIO_BASE:-../../../out/j10-069/pd096/pack/ko}")
k=../../kernel_device_modules-6.12/sound/soc/mediatek/mt6885
a="$o/build/sound/soc"
d="$a/mediatek/mt6885"
b="$o/build/platform"
mkdir -p "$b" "$d" "$a"/{codecs,mediatek/common} "$o/ko"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out-vendor/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
cp "$g/common/sound/soc/mediatek/common/mtk-btcvsd.c" j10-sco.h "$b/"
cp "$k"/*.h "$k/mt6885-mt6359p.c" "$d/"
cp "$v"/sound/soc/mediatek/common/*.h "$a/mediatek/common/"
cp "$v"/sound/soc/codecs/*.h "$a/codecs/"
echo "091c6860586b216aaf45d957181a28a31e6c56ee68d73e60d04023af0b5c20fd  $b/mtk-btcvsd.c" | sha256sum -c -
echo "10109158910f076941702df3114eb65652f3575de9ca7bbf81dc2fec20620fb8  $d/mt6885-mt6359p.c" | sha256sum -c -
patch -s -F0 -d "$b" -p0 < platform.patch
patch -s -F0 -d "$d" -p0 < machine.patch
echo 'obj-m += mtk-btcvsd.o' > "$b/Kbuild"
cat > "$d/Kbuild" <<'KBUILD'
obj-m += mt6885-mt6359p.o
ccflags-y += -DCONFIG_DEVICE_MODULES_SND_SOC_MTK_BTCVSD=1
ccflags-y += -I$(DEVICE_MODULES_PATH)/include -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include
ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/misc/mediatek/include/mt-plat/mt6885/include
KBUILD
# Use CRCs actually exported by the baseline ramdisk.
for name in mtk-sp-spk-amp snd-soc-mt6885-afe snd-soc-mt6359; do
  modprobe --show-exports "$stock/$name.ko" |
    awk -v mod="$name" '{printf "%s\t%s\t%s\tEXPORT_SYMBOL\t\n", $1, $2, mod}'
done > "$o/build/providers.symvers"
for src in "$b" "$d"; do
  make -s -j2 -C "$g/common" O="$g/out-vendor" M="$src" ARCH=arm64 LLVM=1 \
      DEVICE_MODULES_PATH="$v" MTK_PLATFORM=mt6885 \
      KBUILD_EXTRA_SYMBOLS="$o/build/providers.symvers" modules
done
for ko in "$b/mtk-btcvsd.ko" "$d/mt6885-mt6359p.ko"; do
  name="${ko##*/}"
  llvm-strip --strip-debug -o "$o/ko/$name" "$ko"
  for table in "$g/out/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    modprobe --dump-modversions "$o/ko/$name" | awk -v m="$name" '
      FILENAME==ARGV[1] {abi[$1]=1; next}
      FILENAME==ARGV[2] {crc[$2]=$1; next}
      FILENAME==ARGV[3] {localcrc[$2]=$1; next}
      {n++; if ($2 in localcrc && localcrc[$2]==$1) next}
      crc[$2]!=$1 || (!($2 in abi) && $2!="module_layout") {print "bad import", $2, $1, crc[$2]; failed=1}
      END {print m, n, "imports checked"; exit failed || !n}' "$g/dl/abi_symbollist.raw" "$table" "$o/build/providers.symvers" -
  done
  modinfo -F vermagic "$o/ko/$name"
done
diff -u <(modinfo -F depends "$stock/mt6885-mt6359p.ko") <(modinfo -F depends "$o/ko/mt6885-mt6359p.ko")
(cd "$o"; sha256sum ko/{mtk-btcvsd,mt6885-mt6359p}.ko > SHA256SUMS; sha256sum -c SHA256SUMS)
