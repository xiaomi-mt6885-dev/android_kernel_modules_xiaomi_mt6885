#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
root=$(realpath ../../../..)
g=${GKI:-$HOME/cannon/gki-6.18.39}
j="$root/out/j10-069"
o=$(realpath -m "${CODEC_OUT:-$j/all106/multimedia/codec}")
vcu=$(realpath "${CONTROL_OUT:-$j/all106/multimedia/control}")
mkdir -p "$o/build"
export TMPDIR="$o"
cmp ../control/query.h "$vcu/query.h"
cmp ../control/vcu.h "$vcu/vcu.h"
(cd "$vcu"; sha256sum -c SHA256SUMS)
cp j10-vcodec-caps.c resources.h caps.h ../control/{vcu,query}.h "$o/build/"
echo 'obj-m := j10-vcodec-caps.o' > "$o/build/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$o/build" ARCH=arm64 LLVM=1 \
    W=1 KBUILD_EXTRA_SYMBOLS="$vcu/Module.symvers" modules
cd "$o"
ko=j10-vcodec-caps.ko
llvm-strip --strip-debug -o "$ko" "build/$ko"
test -z "$(modinfo -F alias "$ko")"
test "$(modinfo -F depends "$ko")" = j10-vcu-ipi
modprobe --dump-modversions "$ko" > versions
for table in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR {crc[$2]=$1; next}
        {n++}
        crc[$2]!=$1 {print "CRC mismatch", $2; bad=1}
        END {print n, "imports checked"; exit bad || !n}' <(cat "$table" "$vcu/Module.symvers") versions
done
awk 'NR==FNR {abi[$1]=1; next}
    $2=="j10_vcu_caps" || $2=="j10_vcu_query" {local++; next}
    !($2 in abi) && $2!="module_layout" {print "not in KMI", $2; bad=1}
    END {exit bad || local!=2}' "$g/dl/abi_symbollist.raw" versions
llvm-nm -u "$ko" | awk '{print $NF}' | LC_ALL=C sort > imports.txt
modinfo -F vermagic "$ko"
sha256sum "$ko" > SHA256SUMS
sha256sum -c SHA256SUMS
cat SHA256SUMS
