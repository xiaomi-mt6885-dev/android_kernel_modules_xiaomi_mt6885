#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${PM_OUT:-../out/pm069}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build" "$o/gki"
export TMPDIR="$o/build"
# Keep all generated state in the PM output tree.
cp -a "$g/out/." "$o/gki/"
cp cezanne/pm/{j10-mcupm.h,j10-mcupm-status.c,j10-mcupm-v1.c,j10-v1.h,j10-cpufreq-status.c,j10-dvfs.c,j10-dvfs.h,j10-6885t.h,j10-dvfsp.c,j10-railmon.h} "$o/build/"
echo 'obj-m += j10-mcupm-status.o j10-mcupm-v1.o j10-cpufreq-status.o j10-dvfs.o j10-dvfsp.o' > "$o/build/Kbuild"
make -s -j2 -C "$g/common" O="$o/gki" M="$o/build" ARCH=arm64 LLVM=1 W=1 modules
cd "$o"

check_module() {
    local name=$1 ko=$1.ko
    llvm-strip --strip-debug -o "$ko" "build/$ko"
    llvm-nm -u "$ko" | awk '{print $NF}' | LC_ALL=C sort > "$name.imports"
    diff -u - "$name.imports"
    local allowed="$o/gki/abi_symbollist.raw" symbols="$g/dl/kernel_aarch64_Module.symvers"
    if [[ "$name" == j10-dvfsp ]]; then
        test "$(modinfo -F depends "$ko")" == j10-dvfs
        awk '$2 ~ /^j10_dvfs_(prepare|v1_plan)$/ && $3=="j10-dvfs" {print}' \
            build/Module.symvers > rail-exports
        test "$(wc -l < rail-exports)" -eq 2
        cat "$symbols" rail-exports > rail-symbols
        { cat "$allowed"; awk '{print $2}' rail-exports; } > rail-allowed
        allowed=rail-allowed
        symbols=rail-symbols
    fi
    if grep -Fvx -f "$allowed" "$name.imports"; then
        exit 1
    fi
    test -z "$(modinfo -F alias "$ko")"
    llvm-objdump -d "$ko" > "$name.asm"
    if grep -E '[[:space:]](smc|hvc)[[:space:]]' "$name.asm"; then
        exit 1
    fi
    modprobe --dump-modversions "$ko" | awk '
      NR==FNR {crc[$2]=$1; next}
      {n++}
      crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
      END {print n, "symbols checked"; exit failed || !n}' "$symbols" -
    modinfo -F vermagic "$ko"
}

check_module j10-mcupm-status <<'SYMS'
__stack_chk_fail
dev_driver_string
device_is_bound
mutex_trylock
mutex_unlock
of_device_is_available
of_device_is_compatible
of_find_node_opts_by_path
of_machine_compatible_match
platform_get_resource_byname
strcmp
SYMS
check_module j10-mcupm-v1 <<'SYMS'
__mutex_init
__platform_driver_register
__stack_chk_fail
__tracepoint_rwmmio_post_read
__tracepoint_rwmmio_read
dev_err_probe
device_is_bound
devm_ioremap_resource
devm_kmalloc
log_post_read_mmio
log_read_mmio
mutex_lock
mutex_trylock
mutex_unlock
of_address_to_resource
of_device_is_available
of_device_is_compatible
of_find_node_opts_by_path
of_machine_compatible_match
of_property_count_elems_of_size
of_property_match_string
of_property_read_string_helper
of_property_read_variable_u32_array
platform_driver_unregister
platform_get_resource_byname
regmap_read
snprintf
syscon_node_to_regmap
sysfs_emit
SYMS
check_module j10-cpufreq-status <<'SYMS'
__ioremap_prot
__stack_chk_fail
__tracepoint_rwmmio_post_read
__tracepoint_rwmmio_read
arm64_use_ng_mappings
iounmap
log_post_read_mmio
log_read_mmio
of_address_to_resource
of_device_is_available
of_device_is_compatible
of_find_node_opts_by_path
of_machine_compatible_match
sysfs_emit_at
SYMS
check_module j10-dvfs <<'SYMS'
__stack_chk_fail
memcpy
memset
of_address_to_resource
of_device_is_available
of_device_is_compatible
of_find_node_opts_by_path
of_get_property
of_machine_compatible_match
of_property_read_variable_u32_array
sysfs_emit_at
SYMS
check_module j10-dvfsp <<'SYMS'
__mutex_init
__of_parse_phandle_with_args
__platform_driver_register
__stack_chk_fail
dev_driver_string
dev_get_regmap
device_is_bound
devm_hwmon_device_register_with_info
devm_kmalloc
j10_dvfs_prepare
j10_dvfs_v1_plan
memset
mutex_lock
mutex_trylock
mutex_unlock
of_device_is_available
of_device_is_compatible
of_find_device_by_node
of_find_node_opts_by_path
of_property_read_string
platform_driver_unregister
put_device
regmap_get_device
regmap_read
spmi_find_device_by_of_node
strcmp
sysfs_emit
SYMS
sha256sum j10-{mcupm,cpufreq}-status.ko j10-dvfs.ko j10-mcupm-v1.ko j10-dvfsp.ko > SHA256SUMS
sha256sum -c SHA256SUMS
