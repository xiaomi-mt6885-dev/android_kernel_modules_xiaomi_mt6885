#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../../.."
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${PUMP_OUT:-../out/j10-pump}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build"
export TMPDIR="$o/build"
cp cezanne/charge/pump/{j10-bq25968.c,pump.h} cezanne/bq2597x/sample.h "$o/build/"
cp ../stock/drivers/power/supply/ti_cezanne/bq25970_reg.h "$o/build/"
cd "$o"
echo '8e1a75262a844572d8eaa2451de1b6167a67fc028b5f6064252de0441ebea059  build/bq25970_reg.h' | sha256sum -c -
echo 'obj-m += j10-bq25968.o' > build/Kbuild
make -s -j2 -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 W=1 M="$o/build" modules
llvm-strip --strip-debug -o j10-bq25968.ko build/j10-bq25968.ko
llvm-nm -u j10-bq25968.ko | awk '{print $NF}' | LC_ALL=C sort > imports.txt
test -z "$(modinfo -F alias j10-bq25968.ko)"
test -z "$(modinfo -F depends j10-bq25968.ko)"
diff -u - imports.txt <<'SYMBOLS'
__mutex_init
__stack_chk_fail
devm_kmalloc
devm_power_supply_register
i2c_del_driver
i2c_register_driver
i2c_smbus_read_byte_data
i2c_smbus_read_word_data
mutex_lock
mutex_unlock
of_device_is_available
of_device_is_compatible
of_find_node_opts_by_path
of_machine_compatible_match
of_property_read_variable_u32_array
power_supply_get_by_name
power_supply_get_drvdata
power_supply_put
sysfs_emit
SYMBOLS
if grep -Fvx -f "$g/out/abi_symbollist.raw" imports.txt; then exit 1; fi
modprobe --dump-modversions j10-bq25968.ko > versions
for table in "$g/out/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR {crc[$2]=$1; next}
        {n++}
        crc[$2]!=$1 {print "CRC mismatch", $2; bad=1}
        END {print n, "imports checked"; exit bad || !n}' "$table" versions
done
modinfo -F vermagic j10-bq25968.ko
sha256sum j10-bq25968.ko > SHA256SUMS
sha256sum -c SHA256SUMS
