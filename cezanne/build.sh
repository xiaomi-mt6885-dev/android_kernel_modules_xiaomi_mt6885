#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
o=$(realpath -m "${OUT:-../out}")
mkdir -p "$o"/{io,ko}
test "$(cat "$g/out/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
cp cannon/ack618/io/{Kbuild,*.h,*.c} "$o/io/"
cp cezanne/early.c "$o/io/cezanne-early.c"
cp cezanne/disp-handoff.c "$o/io/cezanne-disp-handoff.c"
cp cezanne/gce-clock.c "$o/io/cezanne-gce-clock.c"
cp cezanne/mm-clock.c "$o/io/cezanne-mm-clock.c"
cp kernel_device_modules-6.12/drivers/ufs/ufs-mt6853.c "$o/io/ufs-mt6885.c"
v=kernel_device_modules-6.12
mkdir -p "$o/io"/{linux,uapi/linux}
cp "$v"/drivers/char/rpmb/{core.c,cdev.c,cannon-legacy.c,rpmb-cdev.h} "$o/io/"
for dir in linux uapi/linux; do cp "$v/include/$dir/rpmb.h" "$o/io/$dir/"; done
# Use the MTK RPMB ABI in staged files only.
sed -i 's|<linux/rpmb.h>|"linux/rpmb.h"|g' "$o/io"/{core.c,cdev.c,cannon-legacy.c,ufs-mt6885.c,rpmb-cdev.h}
cat >> "$o/io/Kbuild" <<'KBUILD'
obj-m += cezanne-disp-handoff.o
obj-m += cezanne-mm-clock.o cezanne-gce-clock.o cezanne-early.o ufs-mt6885.o
obj-m += rpmb-mtk-core.o
rpmb-mtk-core-y := core.o cdev.o cannon-legacy.o
$(foreach o,$(rpmb-mtk-core-y) ufs-mt6885.o,$(eval CFLAGS_$(o) += -I$(src) -DCONFIG_CANNON_BRINGUP=1 -DCONFIG_RPMB_INTF_DEV=1 -DCONFIG_MTK_RPMB=1))
CFLAGS_ufs-mt6885.o += -I$(srctree)/drivers/ufs/host -I$(srctree)/drivers/ufs/core
KBUILD
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 LLVM_IAS=1 M="$o/io" -j8 modules
for name in mtk_wdt cezanne-disp-handoff cezanne-mm-clock cezanne-gce-clock cezanne-early rpmb-mtk-core ufs-mt6885 phy-mtk-tphy mtu3; do
 llvm-strip --strip-debug -o "$o/ko/$name.ko" "$o/io/$name.ko"
done
mkdir -p "$o/isee"
cp -r kernel_device_modules-6.12/drivers/tee/teei/400/. "$o/isee/"
echo "subdir-ccflags-y += -DCONFIG_MICROTRUST_TEE_SUPPORT_MODULE=1 -DCONFIG_MICROTRUST_TZ_DRIVER_MODULE=1 -DCONFIG_MICROTRUST_VFS_DRIVER_MODULE=1 -DCONFIG_MICROTRUST_KEYMASTER_DRIVER_MODULE=1 -DCONFIG_MICROTRUST_FP_DRIVER_MODULE=1 -DCONFIG_MICROTRUST_TZ_LOG=1" >> "$o/isee/Makefile"
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 LLVM_IAS=1 M="$o/isee" -j8 modules
llvm-strip --strip-debug -o "$o/ko/isee.ko" "$o/isee/isee.ko"
bash cezanne/power.sh
bash cezanne/rtc.sh
mkdir -p "$o/led"
cp cezanne/led/* "$o/led/"
cp cezanne/gt9896.c "$o/led/"
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 LLVM_IAS=1 M="$o/led" -j6 modules
for led in gt9896 leds-aw2015 i2c-clock; do
 llvm-strip --strip-debug -o "$o/ko/$led.ko" "$o/led/$led.ko"
done
mkdir -p "$o/haptic"
cp "$v/drivers/input/misc/aw8697_haptic/"*.[ch] "$o/haptic/"
cat > "$o/haptic/Makefile" <<'KBUILD'
obj-m += haptic.o
haptic-objs := aw_haptic.o ringbuffer.o aw8697.o aw86927.o
KBUILD
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 LLVM_IAS=1 M="$o/haptic" -j8 modules
llvm-strip --strip-debug -o "$o/ko/haptic.ko" "$o/haptic/haptic.ko"
while read -r name; do
 case "$name" in rtc-mt6397|cs_dsp|mt6885-mt6359p|snd-soc-mt6885-afe|snd-soc-wm-adsp|snd-soc-cs35l41*) continue;; esac
 [[ "$name" == cez-mfg || "$name" == gt9896 || "$name" == i2c-clock || "$name" == leds-aw2015 || "$name" == haptic || "$name" == pmic-clock || "$name" == cezanne-*-clock || "$name" == cezanne-disp-handoff ]] && continue
 file=$(find "$o/vendor" "$g/modules/gki-ko/ack-helpers" -name "$name.ko" -print -quit)
 test -n "$file" || { echo "Run bash cezanne/graphics.sh first: missing $name"; exit 1; }
 llvm-strip --strip-debug -o "$o/ko/$name.ko" "$file"
done < cezanne/graphics.load
aarch64-linux-gnu-gcc -static -Os -Wall -Werror -s cezanne/init.c -o "$o/cezanne-init"
bash cezanne/audio.sh
python3 -B cezanne/pack.py "$g" "$o" "${BACKUPS:-../backups}"
