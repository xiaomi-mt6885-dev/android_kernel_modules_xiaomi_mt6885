#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Run after cezanne/build.sh, before the final v4 pack.
set -euo pipefail
cd "$(dirname "$0")/../.."
o=$(realpath -e "${OUT:?Set OUT to the J10 build directory}")
g=$(realpath -e "${GKI:-$HOME/cannon/gki-6.18.39}")
export REBOOT_OUT="$o/reboot" GKI="$g"

# The notifier uses the owner's private struct mt6397_rtc layout.
v=kernel_device_modules-6.12
for file in include/linux/mfd/{mt6397/rtc.h,mt6359p/registers.h} drivers/mfd/mt6397-core.c; do
    cmp "$v/$file" "$o/vendor/$file"
done
cmp "$v/drivers/rtc/rtc-mt6397.c" "$o/rtc/rtc-mt6397.c"
for file in "$g/dl/kernel_aarch64_Module.symvers" "$g/out-vendor/abi_symbollist.raw" \
            "$o/merged.dtb" "$o/ko/"{mt6397,rtc-mt6397}.ko; do
    [[ -s "$file" ]] || { echo "Missing input $file" >&2; exit 1; }
done

bash cezanne/reboot/test.sh --target-only "$o/merged.dtb"
bash cezanne/reboot/build.sh
ko="$REBOOT_OUT/j10-reboot.ko"
magic=$(modinfo -F vermagic "$ko")
for file in "$o/ko/"{mt6397,rtc-mt6397}.ko "$ko"; do
    name=$(basename "$file" .ko)
    if [[ -z "$magic" || $(modinfo -F name "$file") != "${name//-/_}" ||
          $(modinfo -F vermagic "$file") != "$magic" ]]; then
        echo "Incompatible module $file" >&2
        exit 1
    fi
done

install -m 0644 "$ko" "$o/ko/j10-reboot.ko"
cmp "$ko" "$o/ko/j10-reboot.ko"
echo "Staged $o/ko/j10-reboot.ko"
