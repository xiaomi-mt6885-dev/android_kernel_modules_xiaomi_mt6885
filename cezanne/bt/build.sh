#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Build MT6885 BTIF and the character driver in a private staging directory.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
m=$(realpath "$here/../..")
g=${GKI:-$HOME/cannon/gki-6.18.39}
v="$m/kernel_device_modules-6.12"
x=${XAGA:-$HOME/xaga/xaga-6.12-kernel}
o=$(realpath -m "${BT_OUT:-$m/../out/bt068}")
w=$(realpath "${WIFI_OUT:-$m/../out/wifi068}")
vsym=$(realpath "${VENDOR_SYMVERS:-$m/../out/vendor/Module.symvers}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mm() {
    make -s -j"${JOBS:-4}" -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 \
        CONFIG_MTK_PLATFORM=mt6885 DEVICE_MODULES_PATH="$v" TARGET_BUILD_VARIANT=user "$@" modules
}
if [[ -n ${BT_DTB:-} ]]; then
    python3 -B "$here/check_dt.py" "$BT_DTB"
fi
mkdir -p "$o"/{btif,bt,ko,clock}
cd "$o"
rsync -a --checksum "$v/drivers/misc/mediatek/btif/" btif/
rsync -a --checksum "$x"/vendor/mediatek/kernel_modules/connectivity/bt/mt66xx/{6885,include,btif} bt/
patch --batch --fuzz=0 -p1 < "$here/mt6885.patch"
patch --batch --fuzz=0 -p1 < "$here/fem/connfem.patch"
cp "$here"/{j10-btif-clock,j10-bt-fw}.c clock/
echo 'obj-m += j10-btif-clock.o j10-bt-fw.o' > clock/Kbuild
mm M="$o/clock"
ci="$w/connv2"
du="$ci/conn_drv/connv2/debug_utility"
incs="-I$v/include -I$v/drivers/misc/mediatek/include -I$w/connfem/include -I$ci/include -I$du -I$du/include -I$du/metlog -I$du/connsyslog -I$du/coredump -I$ci/adaptor/coredump -I$ci/adaptor/connsyslog"
flags="-Wno-error=missing-prototypes -DCONFIG_MTK_COMBO_CHIP_CONSYS_6885=1 -DCONFIG_MTK_BTIF_MODULE=1 $incs"
deps="$vsym $w/connfem/Module.symvers $ci/Module.symvers"
mm M="$o/btif" CONFIG_MTK_BTIF=m KCFLAGS="$flags" KBUILD_EXTRA_SYMBOLS="$deps"
mm M="$o/bt/6885" KO_PATH="$o/bt/6885" KCFLAGS="$flags -I$x/kernel/kernel_device_modules-6.12/include" KBUILD_EXTRA_SYMBOLS="$deps $o/btif/Module.symvers"
tar xOf "$g/dl/system_dlkm_staging_archive.tar.gz" ./flatten/lib/modules/bluetooth.ko > bluetooth.ko
echo 'd033c8a769672d32d38c2fe3bbe66f901a596f5e40fa1bd137dd9fde5277a0a4  bluetooth.ko' | sha256sum -c -
expected=$(modinfo -F vermagic bluetooth.ko)
[[ -n "$expected" && $(modinfo -F vermagic "$w/ko/rfkill.ko") == "$expected" ]]
for mod in bluetooth.ko clock/j10-btif-clock.ko clock/j10-bt-fw.ko btif/common/btif_drv.ko bt/6885/bt_drv_6885.ko; do
    [[ $(modinfo -F vermagic "$mod") == "$expected" ]]
    modprobe --dump-modversions "$mod" | awk '
        NR==FNR {crc[$2]=$1; next}
        crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
        END {exit failed || !FNR}' <(cat "$g/out-vendor/Module.symvers" "$vsym" \
            "$ci/Module.symvers" "$w/connfem/Module.symvers" btif/Module.symvers) -
    cp "$mod" ko/
    if [[ "$mod" != bluetooth.ko ]]; then llvm-strip --strip-debug "ko/${mod##*/}"; fi
    printf '%s depends on %s\n' "$mod" "$(modinfo -F depends "$mod")"
done
cmp bluetooth.ko ko/bluetooth.ko
modinfo -F depends ko/bluetooth.ko | grep -qx rfkill
modprobe --dump-modversions ko/bt_drv_6885.ko | awk '
    $2=="connsys_log_init" {log_init=1}
    $2=="connsys_coredump_init" {dump_init=1}
    END {exit !log_init || dump_init}'
sha256sum ko/{bluetooth,j10-btif-clock,j10-bt-fw,btif_drv,bt_drv_6885}.ko > SHA256SUMS
