#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Host build only. Do not add the GPS or ConnInfra modules to the ramdisk.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(realpath "$here/../..")
g=$(realpath -e "${GKI:-$HOME/cannon/gki-6.18.39}")
src=$(realpath -e "${GPS_V010:?set GPS_V010 to gps/data_link/plat/v010}")
ci=$(realpath -e "${CONNINFRA:?set CONNINFRA to a compiled connv2 tree}")
out=$(realpath -m "${GPS_OUT:?set GPS_OUT to a new output directory}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH" LC_ALL=C
release=$(<"$g/out/include/config/kernel.release")
if [[ "$release" != 6.18.* || "$release" != "$(<"$g/out-vendor/include/config/kernel.release")" ]]; then
    echo "Expected matching ACK 6.18 and vendor releases" >&2
    exit 1
fi
magic="$release SMP preempt mod_unload modversions aarch64"
if [[ ! -s "$ci/include/conninfra.h" || ! -s "$ci/Module.symvers" ||
      $(modinfo -F name "$ci/conninfra.ko") != conninfra ||
      $(modinfo -F vermagic "$ci/conninfra.ko") != "$magic" ]]; then
    echo "Need matching compiled ConnInfra sources, module and exports" >&2
    exit 1
fi
if [[ "$out" = "$src/"* || "$out" = "$ci/"* || "$out" = *[[:space:]]* ]]; then
    echo "Use a separate output path without spaces" >&2
    exit 1
fi
mkdir -p "$(dirname "$out")"
mkdir "$out"
cd "$out"
# The actual provider binary must match the table consumed by modpost.
modprobe --show-exports "$ci/conninfra.ko" | awk '{print $1, $2}' | sort > exports
awk '$3 == "conninfra" {print $1, $2}' "$ci/Module.symvers" | sort > symvers
if [[ ! -s exports ]] || ! cmp exports symvers; then
    echo "ConnInfra binary and symbol versions disagree" >&2
    exit 1
fi
python3 -B "$here/stage.py" "$src" "$out/v010"
patch -s -F0 -d v010 -p1 < "$here/j10-v010.patch"
make -s -j"${JOBS:-4}" -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 \
    M="$out/v010" DEVICE_MODULES_PATH="$root/kernel_device_modules-6.12" \
    CONFIG_MTK_PLATFORM=mt6885 TARGET_BUILD_VARIANT=user \
    KCFLAGS="-fdebug-prefix-map=$out=cezanne-gps" \
    CONNINFRA_SRC_FOLDER="$ci" KBUILD_EXTRA_SYMBOLS="$ci/Module.symvers" modules

ko=gps_drv_dl_v010.ko
llvm-strip --strip-debug -o "$ko" "v010/$ko"
if [[ $(modinfo -F vermagic "$ko") != "$magic" || $(modinfo -F depends "$ko") != conninfra ]]; then
    echo "GPS module metadata mismatch" >&2
    exit 1
fi
modprobe --dump-modversions "$ko" > imports
for table in "$g"/{out,out-vendor}/Module.symvers; do
    awk '
        FILENAME != ARGV[3] {
            if (($2 in crc) && crc[$2] != $1) bad[$2] = 1
            crc[$2] = $1
            if (FILENAME == ARGV[2] && $3 == "conninfra") conn[$2] = 1
            next
        }
        {count++; external += ($2 in conn)}
        crc[$2] != $1 || bad[$2] {print "CRC mismatch", $2 > "/dev/stderr"; fail=1}
        END {
            if (fail || !count || !external) exit 1
            print count, "import CRCs including", external, "ConnInfra exports match", ARGV[1]
        }' "$table" "$ci/Module.symvers" imports
done
mkdir ko
mv "$ko" ko/
sha256sum "ko/$ko" > SHA256SUMS
sha256sum -c SHA256SUMS
echo "Offline GPS build verified in $out"
