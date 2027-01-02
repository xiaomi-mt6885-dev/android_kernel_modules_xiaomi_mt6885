#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
dt=$(realpath "$1")
cd "$(dirname "$0")"
o=$(realpath "$SSPM_OUT")
cmp ../sspm/layout.h "$o/build/layout.h"
cmp cfg.h "$o/build/cfg.h"
patch -s --batch --forward --fuzz=0 -o "$o/check.c" ../sspm/j10-sspm.c < owner.patch
cmp "$o/check.c" "$o/build/j10-sspm.c"
m=../../../../stock/drivers/misc/mediatek
p="$m/sspm/mt6885"
d="$m/timer/timesync"
{
    grep '^#define SHAREMBOX_' "$p/sspm_mbox_pin.h" -A1 | sed '/^--$/d' | awk '!seen[$0]++'
    sed -n '/^struct sspm_reserve_mblock {/,/^};/p' "$m/sspm/v2/sspm_reservedmem.h"
    sed -n '/^enum {/,/^};/p; /^#define SSPM_PLT_LOGGER_BUF_LEN/p; /^static struct sspm_reserve_mblock/,/^};/p' "$p/sspm_reservedmem_define.h"
    grep '^#define MCDI_MBOX' "$m/base/power/mcdi/mt6885/mtk_mcdi_reg.h"
    sed -n '/^enum mbox_idx {/,/^};/p' "$d/mtk_sys_timer_mbox.h"
    grep '^#define TIMESYNC_' "$d/mtk_sys_timer_typedefs.h" | sed 's/(1 << TIMESYNC_HEADER_FREEZE_OFS)/(1U << TIMESYNC_HEADER_FREEZE_OFS)/'
    sed -n '/^static void sys_timer_timesync_update_sspm(/,/^}/p' "$d/mtk_sys_timer.c"
} > "$o/stock.inc"
grep -q '^#define MCDI_SSPM_INTF' "$m/base/power/mcdi/mt6885/mtk_mcdi_plat.h"
python3 -B - "$dt" "$o" <<'PY'
import gzip, sys, subprocess
from pathlib import Path
tree, root = sys.argv[1:]
node = '/sspm@10400000'
pool = '/reserved-memory/reserve-memory-sspm_share'
def get(t, n, key, fmt='s'):
    return subprocess.check_output(['fdtget', '-t', fmt, t, n, key], text=True).split()
cfg = gzip.open('../../../../backups/config.gz','rt').read().splitlines()
for flag in ('MTK_MET_MEM_ALLOC','MTK_GMO_RAM_OPTIMIZE'):
    assert '# CONFIG_'+flag+' is not set' in cfg
assert 'CONFIG_MTK_TINYSYS_SSPM_SUPPORT=y' in cfg and 'CONFIG_MTK_TIMER_TIMESYNC=y' in cfg
assert {'mediatek,mt6885', 'xiaomi,cezanne'} <= set(get(tree,'/','compatible'))
for t in (tree,'../../../../backups/live.dtb'):
    assert get(t, node, 'compatible') == ['mediatek,sspm']
    assert get(t, node, 'reg-names') == ['sspm_base','cfgreg'] + [
        f'mbox{i}_{part}' for i in range(5) for part in ['base','set','clr']]
    assert get(t, node, 'interrupt-names') == ['ipc']+[f'mbox{i}' for i in range(5)]
    assert get(t, pool, 'compatible') == ['mediatek,reserve-memory-sspm_share']
    assert get(t, pool, 'no-map', 'u') == [] and get(t, pool, 'status', 'bx') in (['6f','6b','61','79'], ['6f','6b','61','79','0'])
    assert get(t, pool, 'size','x') == ['0','910000']
    assert get(t, pool, 'alignment','x') == ['0','10000']
    assert get(t, pool, 'alloc-ranges','x') == ['0','40000000','0','60000000']
    for key, count in [('reg', 68), ('interrupts', 18)]:
        values = get(t, node, key, 'u')
        assert len(values)==count and values == get(tree, node, key, 'u')
with (Path(root)/'board.inc').open('w') as f:
    for key in ['reg', 'interrupts']:
        f.write('static u32 '+key+'[] = {'+', '.join(get(tree,node,key,'u'))+'};\n')
print('PASS 4.14 and 106 SSPM region, mailbox names, addresses and IRQs')
PY
for cc in gcc clang; do
    "$cc" -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -no-pie -O2 \
        -fsanitize=undefined,address -fno-sanitize-recover=all -I"$o" test.c -o "$o/test-$cc"
    "$o/test-$cc"
done
(cd "$o"; sha256sum -c SHA256SUMS)
