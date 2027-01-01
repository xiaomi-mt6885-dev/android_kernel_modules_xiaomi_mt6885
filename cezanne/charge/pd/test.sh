#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../../.."
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{sample.inc,test,mutant.dtb}; rmdir "$tmp"' EXIT
stage=${PD_OUT:-../out/j10-pd}/build
awk '
    /^#define (MTK|PD|J10_OFFLINE_HOLD_MS) / {print}
    /^static const char \*real_name\(/ || /^static void sample\(/ {emit=1}
    emit {print}
    /^}/ {emit=0}
' "$stage/j10-micharge.c" > "$tmp/sample.inc"
"${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$tmp" cezanne/charge/pd/test-mi.c -o "$tmp/test"
"$tmp/test"
if [[ $# -gt 0 ]]; then
    check=cezanne/charge/pd/check_dt.py
    python3 -B "$check" "$1"
    bad=$tmp/mutant.dtb
    for edit in 'usb_type_c@4e/connector sink-pdos 4019096 2d0c8' \
                'usb_type_c@4e/connector source-pdos 4019096' \
                'subpmic@34/charger richtek,vinovp-microvolt 632ea0' \
                'subpmic@34/charger io-channels 302 1 302 5 302 9'; do
        read -ra args <<< "$edit"
        cp "$1" "$bad"
        fdtput -t x "$bad" "/i2c5@11F00000/${args[0]}" "${args[@]:1}"
        if python3 -B "$check" "$bad" >/dev/null 2>&1; then
            echo "Unexpected DT acceptance of $edit" >&2
            exit 1
        fi
    done
    echo 'PASS rejected 2 A, source PDOs, mismatched OVP and incorrect junction ADC'
fi
