#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "$(dirname "$0")/.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
o=$(realpath -m "${OUT:-../out}")
mkdir -p "$o/conn-clock" "$o/ko"
cp cezanne/conn-clock.c "$o/conn-clock/"
echo 'obj-m += conn-clock.o' > "$o/conn-clock/Kbuild"
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 M="$o/conn-clock" -j3 modules
llvm-strip --strip-debug -o "$o/ko/conn-clock.ko" "$o/conn-clock/conn-clock.ko"
