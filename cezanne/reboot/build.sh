#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=$(realpath "${GKI:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${REBOOT_OUT:-../out/j10-069/reboot076}")
v=$(realpath kernel_device_modules-6.12/include/linux/mfd)
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build" "$o/gki"
export TMPDIR="$o/build"
cp -a "$g/out-vendor/." "$o/gki/"
cp cezanne/reboot/j10-reboot.c "$o/build/"
echo 'obj-m += j10-reboot.o' > "$o/build/Kbuild"
# Match the vendor struct mt6397_rtc layout used by cezanne/rtc.sh.
make -s -C "$g/common" O="$o/gki" M="$o/build" ARCH=arm64 LLVM=1 W=1 \
    KCFLAGS="-fdebug-prefix-map=$o=. -I$v/../.. -include $v/mt6359p/registers.h -include $v/mt6397/rtc.h" modules
cd "$o"
ko=j10-reboot.ko
llvm-strip --strip-debug -o "$ko" "build/$ko"
llvm-nm -u "$ko" | awk '{print $NF}' | LC_ALL=C sort > imports.txt
diff -u - imports.txt <<'SYMS'
__stack_chk_fail
_printk
dev_driver_string
dev_get_regmap
device_is_bound
ktime_get
mutex_trylock
mutex_unlock
of_device_is_available
of_device_is_compatible
of_find_device_by_node
of_find_node_opts_by_path
of_machine_compatible_match
of_property_read_variable_u32_array
platform_get_resource
put_device
register_reboot_notifier
regmap_read
regmap_update_bits_base
regmap_write
strcmp
unregister_reboot_notifier
usleep_range_state
SYMS
test -z "$(modinfo -F alias "$ko")"
test -z "$(modinfo -F depends "$ko")"
test -z "$(modinfo -F parm "$ko")"
llvm-objdump -dr "$ko" > module.asm
if grep -E '[[:space:]](smc|hvc)[[:space:]]' module.asm; then exit 1; fi
if grep -Fvx -f "$o/gki/abi_symbollist.raw" imports.txt; then exit 1; fi
modprobe --dump-modversions "$ko" | awk '
  NR==FNR {crc[$2]=$1; next}
  {n++}
  crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
  END {print n, "symbols checked"; exit failed || !n}' "$g/dl/kernel_aarch64_Module.symvers" -
modinfo -F vermagic "$ko"
sha256sum "$ko" > SHA256SUMS
sha256sum -c SHA256SUMS
