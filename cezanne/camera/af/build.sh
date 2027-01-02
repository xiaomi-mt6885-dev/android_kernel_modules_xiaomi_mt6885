#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../../.."
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${AF_OUT:-../out/j10-af}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build" "$o/gki"
export TMPDIR="$o/build"
cp -a "$g/out/." "$o/gki/"
cp cezanne/camera/af/{j10-af.c,af-core.h,af-abi.h} cezanne/camera/fan53870-voltage.h "$o/build/"
echo 'obj-m += j10-af.o' > "$o/build/Kbuild"
make -s -j2 -C "$g/common" O="$o/gki" M="$o/build" ARCH=arm64 LLVM=1 W=1 modules
cd "$o"
ko=j10-af.ko
llvm-strip --strip-debug -o "$ko" "build/$ko"
llvm-nm -u "$ko" | awk '{print $NF}' | LC_ALL=C sort > imports
diff -u - imports <<'IMPORTS'
__arch_copy_from_user
__arch_copy_to_user
__fortify_panic
__mutex_init
__of_parse_phandle_with_args
__stack_chk_fail
alt_cb_patch_nops
compat_ptr_ioctl
dev_driver_string
dev_get_regmap
device_is_bound
devm_i2c_new_dummy_device
i2c_del_driver
i2c_find_device_by_fwnode
i2c_get_match_data
i2c_register_driver
i2c_transfer_buffer_flags
misc_deregister
misc_register
mutex_lock
mutex_trylock
mutex_unlock
of_device_is_available
of_device_is_compatible
of_find_node_opts_by_path
of_machine_compatible_match
of_property_count_elems_of_size
of_property_read_string
of_property_read_variable_u32_array
param_ops_string
put_device
regmap_read
sized_strscpy
strcmp
strncmp
usleep_range_state
IMPORTS
if grep -Fvx -f "$o/gki/abi_symbollist.raw" imports; then exit 1; fi
test -z "$(modinfo -F alias "$ko")$(modinfo -F depends "$ko")"
llvm-objdump -d "$ko" > j10-af.asm
if grep -E '[[:space:]](smc|hvc)[[:space:]]' j10-af.asm; then exit 1; fi
modprobe --dump-modversions "$ko" | awk '
    NR==FNR {crc[$2]=$1; next}
    {n++}
    crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
    END {print n, "symbols checked"; exit failed || !n}' "$g/dl/kernel_aarch64_Module.symvers" -
modinfo -F vermagic "$ko"
modinfo -F parm "$ko"
sha256sum "$ko" > SHA256SUMS
sha256sum -c SHA256SUMS
