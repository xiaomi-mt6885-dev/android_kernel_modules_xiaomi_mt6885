#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
dt=$(realpath "$1")
cd "$(dirname "$0")/../../.."
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${MMOPP_OUT:-../out/mmopp}")/host
mkdir -p "$o/linux"
export TMPDIR="$o"
for name in types module of platform_device pm_opp pm_qos string unaligned; do : > "$o/linux/$name.h"; done
src=../stock/drivers/devfreq/helio-dvfsrc-v3/helio-dvfsrc-opp-mt6885.c
mm=../stock/drivers/misc/mediatek/mmdvfs/mmdvfs_pmqos.c
grep -Fq 'return regulator_get(dev, "vgpu11");' "$(dirname "$src")/helio-dvfsrc-mt6885.c"
# Extract the actual 4.14 map, nominal VCORE calculation and frequency search.
{
    echo 'static void reference(u32 word134) {'
    sed -n -E 's/^[[:space:]]*set_(ddr|vcore)_opp\(VCORE_DVFS_OPP_([0-9]+), [A-Z]+_OPP_([0-9]+)\);/ref_\1[\2] = \3;/p' "$src"
    echo 'int val = word134 & 7;'
    echo 'int vcore_opp_0_uv, vcore_opp_1_uv, vcore_opp_2_uv, vcore_opp_3_uv;'
    sed -n '/if (val > 2)/,/vcore_opp_3_uv = 575000 + val;/p' "$src"
    for i in 0 1 2 3; do echo "ref_uv[$i] = vcore_opp_${i}_uv;"; done
    echo '}'
    echo 'static int stock_step(const struct mm_freq *mm_freq, unsigned long freq_value) {'
    echo "int step = 3;"
    sed -n '/for (; step >= 1; step--)/,/^[[:space:]]*}/p' "$mm"
    echo 'return step; }'
} > "$o/reference.h"
test "$(grep -c '^ref_' "$o/reference.h")" = 48
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-sign-compare -fsanitize=undefined \
    -fno-sanitize-recover=all -I"$o" -I"$g/common/scripts/dtc/libfdt" \
    cezanne/pm/mmopp/test.c -l:libfdt.so.1 -o "$o/test"
"$o/test" "$dt" ../backups/live.dtb
