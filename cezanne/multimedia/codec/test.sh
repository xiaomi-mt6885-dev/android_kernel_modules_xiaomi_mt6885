#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
root=$(realpath ../../../..)
g=${GKI:-$HOME/cannon/gki-6.18.39}
j="$root/out/j10-069"
o=$(realpath -m "${CODEC_OUT:-$j/all106/multimedia/codec}")
stock=${J10_STOCK:-$root/stock}/drivers/media/platform/mtk-vcodec
dt=${CODEC_DT:-$j/all105/sco-lk/merged.dtb}
base=${CODEC_STOCK_DT:-$root/backups/live.dtb}
d="$g/common/scripts/dtc/libfdt"
mkdir -p "$o/host"
export TMPDIR="$o/host"
flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter)
san=(-no-pie -fsanitize=address,undefined -fno-sanitize-recover=all)
for mode in dec enc; do
    mkdir -p "$o/host/$mode"
    {
        grep '^#define VCODEC_.*4K_' "$stock/mtk_vcodec_dec.h"
        sed -n '/^static int vidioc_enum_fmt(/,/^}/p; /^static int vidioc_enum_framesizes(/,/^}/p' \
            "$stock/mtk_vcodec_${mode}.c"
    } > "$o/host/$mode/enum.inc"
    "${AARCH64_CC:-aarch64-linux-gnu-gcc}" "${flags[@]}" -DCONFIG_64BIT -D"STOCK_${mode^^}" \
        -I"$stock" -I../control -I"$o/host/$mode" -fsyntax-only test-client.c
done
for cc in gcc clang; do
    echo "Testing $cc"
    for mode in dec enc; do
        "$cc" "${flags[@]}" "${san[@]}" -DCONFIG_64BIT -D"STOCK_${mode^^}" \
            -I"$stock" -I../control -I"$o/host/$mode" test-client.c -o "$o/host/$mode/test-$cc"
        "$o/host/$mode/test-$cc"
    done
    "$cc" "${flags[@]}" "${san[@]}" -I"$d" test-dt.c "$d"/{fdt,fdt_ro,fdt_rw,fdt_wip}.c \
        -o "$o/host/dt-$cc"
    "$o/host/dt-$cc" "$base" "$dt"
done
