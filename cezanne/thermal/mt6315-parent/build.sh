#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../../.."
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${J10_PARENT_OUT:-../out/j10-069/all106/thermal-parent}")
src=cezanne/thermal/mt6315-parent
vendor=kernel_device_modules-6.12
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build/drivers/regulator" "$o/build/include/linux/regulator" "$o/gki"
export TMPDIR="$o/build"
cp -a "$g/out/." "$o/gki/"
d="$o/build/drivers/regulator"
cp "$vendor/include/linux/regulator/mt6315-regulator.h" "$o/build/include/linux/regulator/"
cp "$src/j10-parent.h" "$d/"
python3 -B - "$vendor/drivers/regulator/mt6315-regulator.c" "$d/mt6315-regulator.c" <<'PY'
from pathlib import Path
from hashlib import sha256
import sys
src, dst = map(Path, sys.argv[1:])
data = src.read_bytes()
if sha256(data).hexdigest() != '29e9494753856fc05d3a000747d6cd40c1881568e61c84116fc6e9382741a52a':
    raise ValueError('Review regulator changes before reapplying the isolated bench hook')
probe = 'static int mt6315_regulator_probe('
end = '\treturn 0;\n}\n\nstatic void mt6315_regulator_shutdown('
text = data.decode().replace(probe, '#include "j10-parent.h"\n\n' + probe)
text = text.replace(end, '\tj10_optional_irqs(pdev, chip);\n' + end)
if text.count('j10_optional_irqs(') != 1 or text.count('j10-parent.h') != 1:
    raise ValueError('Hook count')
dst.write_text(text)
PY
echo 'obj-m += mt6315-regulator.o' > "$d/Kbuild"
make -s -j2 -C "$g/common" O="$o/gki" M="$d" ARCH=arm64 LLVM=1 W=1 modules
ko="$o/mt6315-regulator.ko"
llvm-strip --strip-debug -o "$ko" "$d/mt6315-regulator.ko"
llvm-nm -u "$ko" | awk '{print $NF}' | LC_ALL=C sort > "$o/imports"
diff -u "$src/imports.allow" "$o/imports"
if grep -Fvx -f "$o/gki/abi_symbollist.raw" "$o/imports"; then exit 1; fi
test ! -s "$d/Module.symvers"
diff -u <(modinfo -F alias ../out/ko/mt6315-regulator.ko) <(modinfo -F alias "$ko")
modprobe --dump-modversions "$ko" | awk '
    NR==FNR {crc[$2]=$1; next}
    {n++}
    crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
    END {print n, "symbols checked"; exit failed || !n}' "$g/dl/kernel_aarch64_Module.symvers" -
modinfo -F vermagic "$ko"
cd "$o"
sha256sum mt6315-regulator.ko > SHA256SUMS
sha256sum -c SHA256SUMS
