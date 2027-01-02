#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
g=${GKI:-$HOME/cannon/gki-6.18.39}
o=$(realpath -m "${AUDIO_DSP_OUT:-../../../out/j10-069/all105/audio-dsp}")
mkdir -p "$o/build" "$o/ko"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
test "$(cat "$g/out/include/config/kernel.release")" = '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k'
a=../../../stock/drivers/misc/mediatek
cp j10-*.c j10-*.h "$a/adsp/mt6885/adsp_reserved_mem.h" "$a/audio_ipi/common/framework/audio_task.h" "$a/vow/mt6885/vow_hw.h" "$a/scp/mt6885/scp_mbox_layout.h" ../sensors/j10-scp-memory.h "$o/build/"
drivers=(j10-adsp-memory j10-audio-ipi j10-vow-ipi)
scp=$(realpath "${SCP_SYMVERS:-../../../out/j10-069/sensors082/build/Module.symvers}")
awk '$3 ~ /(^|\/)j10-scp-memory$/ && $2=="scp_get_reserve_mem_size"' "$scp" > "$o/build/scp.symvers"
test "$(wc -l < "$o/build/scp.symvers")" -eq 1
printf 'obj-m += %s.o\n' "${drivers[@]}" > "$o/build/Kbuild"
make -s -j2 -C "$g/common" O="$g/out" M="$o/build" ARCH=arm64 LLVM=1 W=1 KBUILD_EXTRA_SYMBOLS="$o/build/scp.symvers" modules
cat "$o/build/scp.symvers" "$o/build/Module.symvers" > "$o/build/providers.symvers"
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
      END {print m, n, "imports checked"; exit failed || !n}' "$g/dl/abi_symbollist.raw" "$table" "$o/build/providers.symvers" -
  done
  modinfo -F vermagic "$ko"
done
(cd "$o"; printf 'ko/%s.ko\n' "${drivers[@]}" | xargs sha256sum > SHA256SUMS; sha256sum -c SHA256SUMS)
