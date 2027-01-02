#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../../.."
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${MMOPP_OUT:-../out/mmopp}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build" "$o/gki"
export TMPDIR="$o/build"
cp -a "$g/out/." "$o/gki/"
cp cezanne/pm/mmopp/{j10-mmopp.c,j10-mmopp.h,constraints.h} "$o/build/"
echo 'obj-m += j10-mmopp.o' > "$o/build/Kbuild"
make -s -j2 -C "$g/common" O="$o/gki" M="$o/build" ARCH=arm64 LLVM=1 W=1 modules
cd "$o"
ko=j10-mmopp.ko
llvm-strip --strip-debug -o "$ko" "build/$ko"
llvm-nm -u "$ko" | awk '{print $NF}' | LC_ALL=C sort > imports
diff -u - imports <<'IMPORTS'
__of_parse_phandle_with_args
__stack_chk_fail
_printk
bcmp
dev_pm_opp_add_dynamic
dev_pm_opp_find_freq_exact
dev_pm_opp_get_level
dev_pm_opp_get_opp_count
dev_pm_opp_get_voltage
dev_pm_opp_put
dev_pm_opp_remove_all_dynamic
dev_pm_qos_add_request
dev_pm_qos_read_value
dev_pm_qos_remove_request
memcpy
memset
of_device_is_available
of_device_is_compatible
of_find_node_opts_by_path
of_find_property
of_get_property
of_machine_compatible_match
of_property_count_elems_of_size
of_property_read_string
of_property_read_string_helper
of_property_read_variable_u32_array
platform_device_register_full
platform_device_unregister
snprintf
strcmp
IMPORTS
if grep -Fvx -f "$o/gki/abi_symbollist.raw" imports; then exit 1; fi
test -z "$(modinfo -F alias "$ko")$(modinfo -F depends "$ko")"
awk '{print $2}' build/Module.symvers | LC_ALL=C sort | diff -u - <(printf '%s\n' j10_mmopp_device j10_mmopp_resolve)
llvm-objdump -d "$ko" > j10-mmopp.asm
if grep -E '[[:space:]](smc|hvc)[[:space:]]' j10-mmopp.asm; then exit 1; fi
modprobe --dump-modversions "$ko" | awk '
    NR==FNR {crc[$2]=$1; next}
    {n++}
    crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
    END {print n, "symbols checked"; exit failed || !n}' "$g/dl/kernel_aarch64_Module.symvers" -
modinfo -F vermagic "$ko"
sha256sum "$ko" > SHA256SUMS
sha256sum -c SHA256SUMS
