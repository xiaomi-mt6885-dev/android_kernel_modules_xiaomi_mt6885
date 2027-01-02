#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
stock=${CEZ_STOCK:-../stock}
o=$(realpath -m "${BQ_OUT:-../out/j10-069/all106/bq}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build"
export TMPDIR="$o/build"
cp cezanne/bq2597x/{Kbuild,j10-bq2597x.c,sample.h,telemetry.h} "$o/build/"
cp "$stock/drivers/power/supply/ti_cezanne/bq25970_reg.h" "$o/build/"
echo "8e1a75262a844572d8eaa2451de1b6167a67fc028b5f6064252de0441ebea059  $o/build/bq25970_reg.h" | sha256sum -c -
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 W=1 M="$o/build" -j2 modules
llvm-strip --strip-debug -o "$o/j10-bq2597x.ko" "$o/build/j10-bq2597x.ko"
cd "$o"
llvm-nm -u j10-bq2597x.ko | awk '{print $NF}' | LC_ALL=C sort > imports.txt
grep -Fx i2c_smbus_read_byte_data imports.txt
# Constrain the final binary to the ACK build's reviewed imports.
diff -u <(LC_ALL=C sort <<'SYMBOLS'
__stack_chk_fail
_printk
i2c_find_device_by_fwnode
i2c_smbus_read_byte_data
i2c_smbus_read_word_data
mutex_trylock
mutex_unlock
of_device_is_available
of_device_is_compatible
of_find_node_opts_by_path
of_machine_compatible_match
of_property_read_variable_u32_array
put_device
sysfs_emit
SYMBOLS
) imports.txt
test -z "$(modinfo -F alias j10-bq2597x.ko)"
test -z "$(modinfo -F depends j10-bq2597x.ko)"
test -s "$g/dl/abi_symbollist.raw"
if grep -Fvx -f "$g/dl/abi_symbollist.raw" imports.txt; then exit 1; fi
modprobe --dump-modversions j10-bq2597x.ko > versions
for table in "$g/out/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR {crc[$2]=$1; next}
        {n++}
        crc[$2]!=$1 {print "CRC mismatch", $2; bad=1}
        END {print n, "imports checked"; exit bad || !n}' "$table" versions
done
modinfo -F vermagic j10-bq2597x.ko
sha256sum j10-bq2597x.ko > SHA256SUMS
sha256sum -c SHA256SUMS
