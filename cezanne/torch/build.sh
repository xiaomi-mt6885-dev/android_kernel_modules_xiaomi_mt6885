#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
o=$(realpath -m "${TORCH_OUT:-../out/j10-torch}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build"
cp cezanne/torch/j10-torch.c kernel_device_modules-6.12/drivers/misc/mediatek/flashlight/flashlight.h "$o/build/"
echo 'obj-m += j10-torch.o' > "$o/build/Kbuild"
make -s -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 M="$o/build" modules
llvm-strip --strip-debug -o "$o/j10-torch.ko" "$o/build/j10-torch.ko"
cd "$o"
modprobe --dump-modversions j10-torch.ko > imports.txt
for table in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR { crc[$2]=$1; next }
        {n++}
        crc[$2]!=$1 {print "CRC mismatch", $2; bad=1}
        END {print n, "imports checked"; exit bad || !n}' "$table" imports.txt
done
sha256sum j10-torch.ko > SHA256SUMS
sha256sum -c SHA256SUMS
