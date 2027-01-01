#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Build into a separate output directory. No connected device is used.
set -euo pipefail
cd "$(dirname "$0")/../../.."
g=$(realpath "${GKI:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${PD_OUT:-../out/j10-pd}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build" "$o/ko"
# The patch includes context-free insertions. Pin both starting files.
sha256sum -c - <<'SUMS'
732e8af41b2eead1c5bdced0ee0048a91869d6211bea7d1f9c4491209fd1116e  cannon/tcpc/cannon_tcpc.c
2141765b2673124a9364a0f42fc1b0dacc4ebc65fdda52b2595f94d26b5974c7  cannon/micharge/cannon_micharge.c
SUMS
cp cannon/tcpc/cannon_tcpc.c "$o/build/j10-tcpm.c"
cp cannon/micharge/cannon_micharge.c "$o/build/j10-micharge.c"
cp kernel_device_modules-6.12/drivers/power/supply/mt6360_charger.c "$o/build/"
patch --batch --fuzz=0 -d "$o/build" -p1 < cezanne/charge/pd/j10.patch
echo 'obj-m += mt6360_charger.o j10-tcpm.o j10-micharge.o' > "$o/build/Kbuild"
make -s -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 M="$o/build" -j4 modules
cd "$o"
for name in mt6360_charger j10-tcpm j10-micharge; do
    llvm-strip --strip-debug -o "ko/$name.ko" "build/$name.ko"
    [[ $(modinfo -F vermagic "ko/$name.ko") == "$(cat "$g/out-vendor/include/config/kernel.release") "* ]]
    for tree in out out-vendor; do
        modprobe --dump-modversions "ko/$name.ko" | awk -v n="$name" -v t="$tree" '
            NR==FNR {if ($3=="vmlinux" || $2=="j10_mt6360_pd_ready") crc[$2]=$1; next}
            $1!=crc[$2] {print n, "missing or wrong CRC", $2; err=1}
            {count++}
            END {print n, t, count, "imports"; exit err || !count}' \
            <(cat "$g/$tree/Module.symvers" build/Module.symvers) -
    done
done
[[ $(modinfo -F depends ko/j10-tcpm.ko) == mt6360_charger ]]
sha256sum ko/*.ko > SHA256SUMS
sha256sum -c SHA256SUMS
