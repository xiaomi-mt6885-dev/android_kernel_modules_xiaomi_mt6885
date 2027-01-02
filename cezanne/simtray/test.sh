#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
dt=$(realpath "${1:-../../../out/j10-069/all105/sco-lk/merged.dtb}")
out=$(realpath -m "${SIMTRAY_OUT:-../../../out/j10-069/all106/simtray}")
mkdir -p "$out"
python3 -B check.py "$dt"
tmp=$(mktemp -d -p "$out")
trap 'rm -rf -- "$tmp"' EXIT
for item in 'status-gpio 2 42 0' 'status-gpio 2 43 1' 'pinctrl-0 2'; do
    cp "$dt" "$tmp/bad.dtb"
    read -r -a args <<< "$item"
    fdtput -t u "$tmp/bad.dtb" /odm/simtray "${args[@]}"
    if python3 -B check.py "$tmp/bad.dtb" 2> "$tmp/err"; then exit 1; fi
    grep -q 'AssertionError' "$tmp/err"
done
for cc in gcc clang; do
    "$cc" -Wall -Wextra -Werror -std=c11 -O2 -fsanitize=undefined -fno-sanitize-recover=all test.c -o "$out/test-$cc"
    "$out/test-$cc"
done
echo "PASS rejected alternate pin, polarity and pinctrl state"
