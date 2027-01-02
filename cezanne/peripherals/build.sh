#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=${GKI:-$HOME/cannon/gki-6.18.39}
o=$(realpath -m "${PERIPHERALS_OUT:-../../../out/j10-069/all105/peripherals}")
mkdir -p "$o/build" "$o/ko"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
cp j10-*.c j10-*.h "$o/build/"
cp ../../../stock/drivers/nfc/pn553.h "$o/build/"
cp ../led/i2c-clock.c "$o/build/"
patch --fuzz=0 "$o/build/i2c-clock.c" < i2c6.patch
drivers=(j10-pwm i2c-clock j10-irtx j10-nq-nci j10-fsa4480)
printf 'obj-m += %s.o\n' "${drivers[@]}" > "$o/build/Kbuild"
make -s -j2 -C "$g/common" O="$g/out" M="$o/build" ARCH=arm64 LLVM=1 W=1 modules
for m in "${drivers[@]}"; do
  ko=$o/ko/$m.ko
  llvm-strip --strip-debug -o "$ko" "$o/build/$m.ko"
  for table in "$g/out/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    modprobe --dump-modversions "$ko" | awk -v m="$m" '
      FILENAME==ARGV[1] {abi[$1]=1; next}
      FILENAME==ARGV[2] {crc[$2]=$1; next}
      FILENAME==ARGV[3] {localcrc[$2]=$1; next}
      {n++; if ($2 in localcrc && localcrc[$2]==$1) next}
      crc[$2]!=$1 || (!($2 in abi) && $2!="module_layout") {print "bad import", $2, $1, crc[$2]; failed=1}
      END {print m, n, "imports checked"; exit failed || !n}' "$g/dl/abi_symbollist.raw" "$table" "$o/build/Module.symvers" -
  done
  modinfo -F vermagic "$ko"
done
(cd "$o"; printf 'ko/%s.ko\n' "${drivers[@]}" | xargs sha256sum > SHA256SUMS; sha256sum -c SHA256SUMS)
