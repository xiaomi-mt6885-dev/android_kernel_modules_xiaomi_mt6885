#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
testroot=$(mktemp -d "$1/rails.XXXXXX")
trap 'rm -rf -- "$testroot"' EXIT
# Only the offline copy is redirected to the fixture.
sed "s|^sys=/sys$|sys=\"\$1\"|" check-rails.sh > "$testroot/check.sh"
reg=$testroot/class/regulator
board=$testroot/firmware/devicetree/base
mkdir -p "$board"
printf 'xiaomi,cezanne\0mediatek,mt6885\0' > "$board/compatible"
make_rail() {
    mkdir -p "$reg/regulator.$1"
    echo "$2" > "$reg/regulator.$1/name"
    echo enabled > "$reg/regulator.$1/state"
    echo on > "$reg/regulator.$1/status"
    echo "$3" > "$reg/regulator.$1/microvolts"
}
check() { sh "$testroot/check.sh" "$testroot"; }
reject() {
    if check > "$testroot/out" 2>&1; then echo "accepted $1"; exit 1; fi
    grep -Fq "inconclusive:" "$testroot/out" || { cat "$testroot/out"; exit 1; }
    ! grep -q '^10uV ' "$testroot/out"
}
make_rail 30 vsram_proc2 1000000
make_rail 55 vsram_proc1 750000
make_rail 15 6_vbuck1 650000
make_rail 19 6_vbuck3 1000000
make_rail 37 vsram_others 750000
check > "$testroot/out"
grep -Fxq '10uV LL=100000/100000 L=65000/75000 CCI=100000/100000' "$testroot/out"
grep -Fq 'PROC1-L below non-hybrid target floor' "$testroot/out"
make_rail 55 VSRAM_PROC1 900000
check > /dev/null
for uv in 906250 643750 0 -1 00750000 750001 750000000 '750000*1' 'a'; do
    echo "$uv" > "$reg/regulator.55/microvolts"
    reject "$uv"
done
make_rail 55 VSRAM_PROC1 750000
echo off > "$reg/regulator.15/status"
reject "RG fallback"
echo on > "$reg/regulator.15/status"
echo disabled > "$reg/regulator.19/state"
reject "disabled RG"
echo enabled > "$reg/regulator.19/state"
make_rail 37 vsram_proc1 750000
reject duplicate
make_rail 37 vsram_others 750000
# Inject a different second round after all first-round reads.
sed '/^second=/i echo 850000 > "$sys/class/regulator/regulator.55/microvolts"' \
    "$testroot/check.sh" > "$testroot/changing.sh"
if sh "$testroot/changing.sh" "$testroot" > "$testroot/out" 2>&1; then exit 1; fi
grep -Fxq 'inconclusive: rail readings changed' "$testroot/out"
echo unknown > "$reg/regulator.30/name"
reject missing
make_rail 30 vsram_proc2 1000000
printf 'xiaomi,cannon\0mediatek,mt6885\0' > "$board/compatible"
reject board
echo "PASS Cezanne supply identification, DA status, 6.25mV steps, limits, stability and firmware units"
