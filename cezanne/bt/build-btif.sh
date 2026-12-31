#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Build the J10 BTIF transport and its clock without the upper radio stack.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(realpath "$here/../..")
vendor="$root/kernel_device_modules-6.12"
g=$(realpath -e "${GKI:-$HOME/cannon/gki-6.18.39}")
out=$(realpath -m "${BTIF_OUT:-$root/../out/btif}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"

if [[ -n ${BT_DTB:-} ]]; then
    python3 -B "$here/check_dt.py" --btif-only "$BT_DTB"
fi
release=$(<"$g/out/include/config/kernel.release")
if [[ -z "$release" || "$release" != "$(<"$g/out-vendor/include/config/kernel.release")" ]]; then
    echo "GKI and vendor kernel releases differ" >&2
    exit 1
fi
mkdir -p "$out"
cd "$out"
stage=$(mktemp -d "$out/build.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
mkdir "$stage/clock" "$stage/ko"
cp -a "$vendor/drivers/misc/mediatek/btif" "$stage/btif"
cp "$here/j10-btif-clock.c" "$stage/clock/"
echo 'obj-m += j10-btif-clock.o' > "$stage/clock/Kbuild"

build_module() {
    make -s -j"${JOBS:-4}" -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 \
        KCFLAGS="-fdebug-prefix-map=$stage=cezanne-btif" \
        DEVICE_MODULES_PATH="$vendor" KBUILD_EXTRA_SYMBOLS= "$@" modules
}
build_module M="$stage/clock"
build_module M="$stage/btif" CONFIG_MTK_BTIF=m

for src in "$stage/clock/j10-btif-clock.ko" "$stage/btif/common/btif_drv.ko"; do
    mod="$stage/ko/${src##*/}"
    llvm-strip --strip-debug -o "$mod" "$src"
    magic=$(modinfo -F vermagic "$mod")
    deps=$(modinfo -F depends "$mod")
    if [[ "$magic" != "$release SMP preempt mod_unload modversions aarch64" || -n "$deps" ]]; then
        echo "Unexpected module metadata for $mod ($magic, depends=$deps)" >&2
        exit 1
    fi
    for table in "$g"/{out,out-vendor}/Module.symvers; do
        modprobe --dump-modversions "$mod" | awk -v name="${mod##*/}" '
            FILENAME != "-" {crc[$2]=$1; next}
            {count++}
            crc[$2]!=$1 {print name, "CRC error", $2, $1, crc[$2] > "/dev/stderr"; failed=1}
            END {
                if (failed || !count) exit 1
                print name, count, "import CRCs match", ARGV[1]
            }' "$table" -
    done
done

mkdir -p ko
cp "$stage"/ko/{j10-btif-clock,btif_drv}.ko ko/
sha256sum ko/{j10-btif-clock,btif_drv}.ko > SHA256SUMS
sha256sum -c SHA256SUMS
printf 'BTIF modules for %s in %s/ko\n' "$release" "$out"
