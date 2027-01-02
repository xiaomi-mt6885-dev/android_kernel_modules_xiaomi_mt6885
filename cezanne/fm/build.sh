#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Stage the MT6635 ConnAC2x driver outside the vendor tree.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(realpath "$here/../..")
g=$(realpath -e "${GKI:-$HOME/cannon/gki-6.18.39}")
src=$(realpath -e "${FM_SRC:?set FM_SRC to the vendor fmradio directory}")
ci=$(realpath -e "${CONNINFRA:?set CONNINFRA to a compiled connv2 tree}")
out=$(realpath -m "${FM_OUT:?set FM_OUT to a new output directory}")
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
mkdir src
(
    cd "$src"
    find . -type f \( -name '*.c' -o -name '*.h' -o -name Kbuild.include -o -name Kbuild \) \
        -print0 | sort -z > "$out/inputs"
    digest=$(xargs -0 sha256sum < "$out/inputs" | sha256sum | cut -d' ' -f1)
    test "$digest" = 4094d773e099321c53d7a45c968e3191fd762f81988bff10f48cd1d197d27db9 || {
        echo "Unexpected FM source revision" >&2
        exit 1
    }
    xargs -0 cp --parents -t "$out/src" < "$out/inputs"
)
patch -s -F0 -d src -p1 < "$here/j10.patch"
vendor="$root/kernel_device_modules-6.12"
cp "$vendor/include/linux/soc/mediatek/mtk_sip_svc.h" src/inc/mtk_sip_svc_vendor.h
make -s -j"${JOBS:-4}" -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 \
    M="$out/src" DEVICE_MODULES_PATH="$root/kernel_device_modules-6.12" \
    CONFIG_MTK_PLATFORM=mt6885 CONFIG_FM_USER_LOAD=1 TARGET_BUILD_VARIANT=user \
    KCFLAGS="-fdebug-prefix-map=$out=cezanne-fm" \
    CONNINFRA_SRC_FOLDER="$ci" KBUILD_EXTRA_SYMBOLS="$ci/Module.symvers" modules

ko=fmradio_drv_connac2x.ko
llvm-strip --strip-debug -o "$ko" "src/$ko"
if [[ $(modinfo -F vermagic "$ko") != "$magic" || $(modinfo -F depends "$ko") != conninfra ]]; then
    echo "FM module metadata mismatch" >&2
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
echo "Offline FM build verified in $out"
