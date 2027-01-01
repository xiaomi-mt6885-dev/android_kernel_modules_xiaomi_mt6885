#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Private test module. No vendor symbols or hardware dependencies.
set -euo pipefail
here=$(realpath "$(dirname "$0")")
root=$(realpath "$here/../../..")
g=$(realpath "${GKI:-$HOME/cannon/gki-6.18.39}")
out=$(realpath -m "${WORKER_OUT:-$root/../out/j10-wifi-worker}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$out/build"
cp "$here"/{smoke.c,wifi_pwr_on.c,j10_worker.h} "$root/cannon/wifi-adaptor/wifi_pwr_on.h" "$out/build/"
cd "$out"
cat >build/Kbuild <<'KBUILD'
obj-m += j10-wifi-worker-test.o
j10-wifi-worker-test-y := wifi_pwr_on.o smoke.o
ccflags-y += -DJ10_WIFI_TEST -DJ10_WIFI_TIMEOUT_MS=250
KBUILD
make -s -j4 -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 M="$out/build" modules
ko=j10-wifi-worker-test.ko
llvm-strip --strip-debug -o "$ko" "build/$ko"
test ! -s build/Module.symvers
test -z "$(modinfo -F depends "$ko")"
test "$(modinfo -F vermagic "$ko" | cut -d' ' -f1)" = "$(cat "$g/out/include/config/kernel.release")"
modprobe --dump-modversions "$ko" >imports.txt
for table in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR { crc[$2]=$1; next }
        {n++}
        crc[$2]!=$1 {print "CRC mismatch", $2; bad=1}
        END {print n, "imports checked"; exit bad || !n}' "$table" imports.txt
done
sha256sum "$ko" > SHA256SUMS
sha256sum -c SHA256SUMS
