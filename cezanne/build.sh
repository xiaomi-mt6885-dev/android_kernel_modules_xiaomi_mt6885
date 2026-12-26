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
cp kernel_device_modules-6.12/drivers/ufs/ufs-mt6853.c "$o/io/ufs-mt6885.c"
cat >> "$o/io/Kbuild" <<'KBUILD'
obj-m += cezanne-early.o ufs-mt6885.o
CFLAGS_ufs-mt6885.o += -I$(srctree)/drivers/ufs/host
KBUILD
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 LLVM_IAS=1 M="$o/io" -j8 modules
for name in mtk_wdt cezanne-early ufs-mt6885 phy-mtk-tphy mtu3; do
 llvm-strip --strip-debug -o "$o/ko/$name.ko" "$o/io/$name.ko"
done
aarch64-linux-gnu-gcc -static -Os -Wall -Werror -s cezanne/init.c -o "$o/cezanne-init"
python3 -B cezanne/pack.py "$g" "$o" "${BACKUPS:-../backups}"
