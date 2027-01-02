#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
o=$(realpath ../../../../out/j10-069/all106/mcupm-next)
export TMPDIR="$o/tmp"
m=../../../../stock/drivers/misc/mediatek
p="$m/mcupm/mt6885"
d="$m/timer/timesync"
l="$m/lpm/modules"
cmp snapshot.h "$o/build/snapshot.h"
cmp ../j10-v1.h "$o/build/j10-v1.h"
cmp ../j10-mcupm.h "$o/build/j10-mcupm.h"
patch -s --batch --forward --fuzz=0 -o "$o/check.c" ../j10-mcupm-v1.c <owner.patch
cmp "$o/check.c" "$o/build/j10-mcupm-v1.c"
{
    sed -n '/^#define MCUPM_MBOX_NO_SUSPEND/,/^#define MCUPM_PLT_INIT/p' "$p/mcupm_driver.h"
    grep '^#define ' "$p/mcupm_ipi_table.h" | grep -v MCUPM_TOTAL
    sed -n '/^enum mbox_idx {/,/^};/p; /^#define SYS_TIMER_MCUPM_/p' "$d/mtk_sys_timer_mbox.h"
    grep '^#define TIMESYNC_' "$d/mtk_sys_timer_typedefs.h" | sed 's/(1 << TIMESYNC_HEADER_FREEZE_OFS)/(1U << TIMESYNC_HEADER_FREEZE_OFS)/'
    sed -n '/^static int sys_timer_mbox_write(/,/^}/p; /^static void sys_timer_timesync_update_sspm(/,/^}/p' "$d/mtk_sys_timer.c"
    sed -n '/^bool mtk_mcupm_cm_is_notified(/,/^}/p; /^int mtk_get_mcupm_.*_mode(/,/^}/p; /^int mtk_get_preferred_cpu_wakeup(/,/^}/p; /^bool mtk_mcupm_is_ready(/,/^}/p' "$l/platform/mt6885/mtk_lp_plat_apmcu_mbox.c"
} > "$o/stock.inc"
dt="$o/../v4/merged.dtb"
live=../../../../backups/live.dtb
node=/mcupm@10300000
python3 -B - "$live" "$dt" "$node" <<'PY'
import gzip, subprocess, sys
live, dt, node = sys.argv[1:]
def get(tree, n, key, fmt='s'):
    return subprocess.check_output(['fdtget', '-t', fmt, tree, n, key], text=True).split()
cfg = gzip.open('../../../../backups/config.gz','rt').read().splitlines()
for flag in ['MACH_MT6885','MTK_TINYSYS_SSPM_SUPPORT','MTK_TINYSYS_MCUPM_SUPPORT','MTK_TIMER_TIMESYNC']:
    assert 'CONFIG_'+flag+'=y' in cfg
assert {'mediatek,mt6885','xiaomi,cezanne'} <= set(get(dt, '/', 'compatible'))
for tree in [live,dt]:
    assert get(tree,node,'compatible')==['mediatek,mcupm']
    assert get(tree,node,'reg-names')==['mcupm_base']+[f'mbox{i}_{k}' for i in range(5) for k in ['base','set','clr','send','recv']]
    assert get(tree,node,'interrupt-names')==[f'mbox{i}' for i in range(5)]
    assert get(tree,node,'interrupts','u')==[str(k) for i in range(5) for k in [0,178+i,4]]
    assert get(tree,node,'reg','x')==get(live,node,'reg','x')
print('PASS original and 106 DT resources, named IRQs and original timer configuration')
PY
read -ra args <<<"$(fdtget -tx "$dt" "$node" reg)"
for cc in gcc clang; do
    flags=(-std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -no-pie -O2
           -fsanitize=undefined,address -fno-sanitize-recover=all -I.. -I"$o" -I"$l/include/mt6885")
    "$cc" "${flags[@]}" ../test-v1.c -o "$o/v1-$cc"
    "$o/v1-$cc" "${args[@]}"
    "$cc" "${flags[@]}" test.c -o "$o/test-$cc"
    "$o/test-$cc"
done
(cd "$o"; sha256sum -c SHA256SUMS)
