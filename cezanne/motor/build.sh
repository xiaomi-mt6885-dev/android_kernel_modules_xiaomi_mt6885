#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
g=${GKI:-$HOME/cannon/gki-6.18.39}
root=$(realpath "$src/../../..")
j=$root/out/j10-069
out=$(realpath -m "${MOTOR_OUT:-$j/all106/periph-next}")
dt=${MOTOR_DT:-$j/pd096/pack/merged.dtb}
pwm=${PWM_SYMBOLS:-$j/all105/peripherals/build/Module.symvers}
grep -q $'\tj10_pwm_burst\t' "$pwm"
mkdir -p "$out"
export TMPDIR="$out"
bash "$src/test-abi.sh" "$out"
for cc in gcc clang; do
    "$cc" -std=gnu11 -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all \
        -iquote "$root/stock/include/uapi/linux" "$src/test.c" -o "$out/test-$cc"
    "$out/test-$cc"
done
tmp=$(mktemp -d "$out/dt.XXXXXXXX")
python3 -B "$src/../peripherals/patch_dt.py" "$dt" "$tmp/pwm.dtb" --motor --ir
python3 -B "$src/prepare.py" "$tmp/pwm.dtb" "$tmp/motor.dtb"
cp "$tmp/pwm.dtb" "$tmp/pin.dtb"
fdtput "$tmp/pin.dtb" /pinctrl/motor_gpio_default/pins_cmd6_dat output-high
if python3 -B "$src/prepare.py" "$tmp/pin.dtb" "$tmp/high.dtb" 2>"$tmp/pin-error"; then
    echo "accepted unexpected STEP drive" >&2
    exit 1
fi
grep -q 'unexpected STEP pin settings' "$tmp/pin-error"
fdtput -t u "$tmp/pwm.dtb" /drv8846@0 motor,step-mode 1
if python3 -B "$src/prepare.py" "$tmp/pwm.dtb" "$tmp/bad.dtb" 2>"$tmp/error"; then
    echo "accepted invalid microstep configuration" >&2
    exit 1
fi
grep -q 'motor,step-mode' "$tmp/error"
echo "J10 IR + DRV8846 DT checks PASS"
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
cp "$src"/{j10-drv8846.c,travel.h} "$src/../peripherals/j10-pwm.h" "$out/"
echo 'obj-m := j10-drv8846.o' > "$out/Kbuild"
make -s -j2 -C "$g/common" O="$g/out-vendor" M="$out" ARCH=arm64 LLVM=1 W=1 KBUILD_EXTRA_SYMBOLS="$pwm" modules
ko="$out/j10-drv8846.ko"
llvm-strip --strip-debug "$ko"
modprobe --dump-modversions "$ko" > "$ko.versions"
grep -q 'j10_pwm_burst' "$ko.versions"
for sv in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR {crc[$2]=$1; next}
         crc[$2]!=$1 {print "bad CRC", $2, $1, crc[$2]; bad=1}
         END {print FNR, "imports";exit bad+0}' <(cat "$sv" "$pwm") "$ko.versions"
done
modinfo -F vermagic "$ko"
test -z "$(modinfo -F alias "$ko")"
(cd "$out"; sha256sum j10-drv8846.ko > SHA256SUMS; sha256sum -c SHA256SUMS; cat SHA256SUMS)
