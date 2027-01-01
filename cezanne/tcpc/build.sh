#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
o=$(realpath -m "${TCPC_OUT:-../out/tcpc}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build"
cp cezanne/tcpc/{Kbuild,j10-tcpc.c} "$o/build/"
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 M="$o/build" -j2 modules
llvm-strip --strip-debug -o "$o/j10-tcpc.ko" "$o/build/j10-tcpc.ko"
cd "$o"
llvm-nm -u j10-tcpc.ko | awk '{print $NF}' | LC_ALL=C sort > imports.txt
grep -Fx i2c_smbus_read_byte_data imports.txt
# Constrain the final binary to the ACK build's reviewed imports.
diff -u <(LC_ALL=C sort <<'SYMBOLS'
__stack_chk_fail
i2c_find_device_by_fwnode
i2c_smbus_read_byte_data
i2c_smbus_read_word_data
mutex_trylock
mutex_unlock
of_device_is_available
of_device_is_compatible
of_find_node_opts_by_path
of_machine_compatible_match
put_device
sysfs_emit
SYMBOLS
) imports.txt
modprobe --dump-modversions j10-tcpc.ko | awk '
    NR==FNR {crc[$2]=$1; next}
    {n++}
    crc[$2]!=$1 {print "CRC mismatch", $2; bad=1}
    END {print n, "imports checked"; exit bad || !n}' "$g/out/Module.symvers" -
sha256sum j10-tcpc.ko > SHA256SUMS
sha256sum -c SHA256SUMS
