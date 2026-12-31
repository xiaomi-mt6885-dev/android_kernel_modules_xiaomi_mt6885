#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
g=${GKI:-$HOME/cannon/gki-6.18.39}
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
o=$(realpath -m "${OUT:-../out}/xmusb")
mkdir -p "$o/build"
cp cezanne/xmusb/{Kbuild,cez-xmusb350.c} "$o/build/"
make -s -C "$g/common" O="$g/out" ARCH=arm64 LLVM=1 LLVM_IAS=1 M="$o/build" -j2 modules
llvm-strip --strip-debug -o "$o/cez-xmusb350.ko" "$o/build/cez-xmusb350.ko"
llvm-nm -u "$o/cez-xmusb350.ko" > "$o/undefined-symbols.txt"
grep -w i2c_smbus_read_word_data "$o/undefined-symbols.txt"
if grep -E 'i2c_.*(write|send|xfer|transfer)|gpiod_|pinctrl_|regulator_|regmap_|irq_request|request_irq' "$o/undefined-symbols.txt"; then
    echo 'Unexpected side-effect capable imports' >&2
    exit 1
fi
sha256sum "$o/cez-xmusb350.ko"
