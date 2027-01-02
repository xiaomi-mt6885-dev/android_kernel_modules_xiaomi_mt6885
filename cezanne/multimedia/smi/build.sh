#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
root=$(realpath ../../../..)
g=${GKI:-$HOME/cannon/gki-6.18.39}
j="$root/out/j10-069"
o=$(realpath -m "${SMI_OUT:-$j/all106/multimedia/smi}")
mkdir -p "$o/build"
export TMPDIR="$o"
cp j10-smi-status.c smi_ports.h "$o/build/"
echo 'obj-m := j10-smi-status.o' > "$o/build/Kbuild"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$o/build" ARCH=arm64 LLVM=1 W=1 modules
cd "$o"
llvm-strip --strip-debug -o j10-smi-status.ko build/j10-smi-status.ko
test -z "$(modinfo -F alias j10-smi-status.ko)"
modprobe --dump-modversions j10-smi-status.ko > versions
llvm-nm -u j10-smi-status.ko | awk '{print $NF}' | LC_ALL=C sort > imports.txt
modinfo -F vermagic j10-smi-status.ko
sha256sum j10-smi-status.ko > SHA256SUMS
sha256sum -c SHA256SUMS
cat SHA256SUMS
