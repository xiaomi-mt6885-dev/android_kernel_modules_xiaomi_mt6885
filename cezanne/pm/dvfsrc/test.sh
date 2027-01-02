#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
root=$(realpath ../../../..)
o="$root/out/j10-069/all106/dvfsrc"
export TMPDIR="$o/tmp"
src="$root/stock/drivers/devfreq/helio-dvfsrc-v3"
for file in sample.h j10-dvfsrc.c ../mmopp/{constraints.h,j10-mmopp.h}; do
    cmp "$file" "$o/build/$(basename "$file")"
done
{
    sed -n '/^int get_cur_vcore_dvfs_opp(void)/,/^}/p' "$src/helio-dvfsrc-ip-v2.c"
    echo 'static void reference(void) {'
    sed -n -E 's/^[[:space:]]*set_(ddr|vcore)_opp\(VCORE_DVFS_OPP_([0-9]+), [A-Z]+_OPP_([0-9]+)\);/\1[\2] = \3;/p' "$src/helio-dvfsrc-opp-mt6885.c"
    sed -n -E 's/^[[:space:]]*\{ (DVFSRC_LEVEL_LABEL_[0-9]+_[0-9]+),[[:space:]]+(0x[[:xdigit:]]+) \},/labels[\1 \/ 4] = \2;/p' "$src/helio-dvfsrc-mt6885.c"
    echo '}'
} > "$o/reference.h"
test "$(grep -Ec '^(vcore|ddr)\[' "$o/reference.h")" = 44
test "$(grep -c '^labels\[' "$o/reference.h")" = 11
python3 -B - "$root" <<'PY'
from pathlib import Path
import gzip, re, subprocess, sys
root = Path(sys.argv[1])
cfg = gzip.open(root / 'backups/config.gz','rt').read().splitlines()
assert 'CONFIG_MACH_MT6885=y' in cfg and 'CONFIG_ARM64=y' in cfg
def get(path, node, prop, mode='s'):
    return subprocess.check_output(['fdtget', '-t', mode, path, node, prop], text=True).split()
for path in [root/'backups/live.dtb', root/'out/j10-069/all106/v4/merged.dtb']:
    n = '/dvfsrc@10012000'
    assert get(path,n,'compatible') == ['mediatek,dvfsrc']
    assert get(path,n,'reg','x') == '0 10012000 0 1000 0 10006000 0 1000'.split()
    assert get(path,n,'interrupts','u') == ['0','249','4']
    for name, addr in [('topckgen','10000000'),('infracfg_ao','10001000')]:
        n = '/'+name+'@'+addr
        assert get(path,n,'compatible') == ['mediatek,'+name,'syscon']
        assert get(path,n,'reg','x') == ['0',addr,'0','1000']
        assert not {'clocks','resets'} & set(subprocess.check_output(['fdtget','-p',path,n],text=True).split())
assert {'xiaomi,cezanne','mediatek,mt6885'} <= set(get(path,'/','compatible'))
stock = root/'stock'
sip = (stock/'drivers/misc/mediatek/include/mt-plat/mtk_secure_api.h').read_text()
assert re.search(r'MTK_SIP_KERNEL_SPM_VCOREFS_ARGS\s*\\\s*\(0x82000226 \| MTK_SIP_SMC_AARCH_BIT\)', sip)
assert re.search(r'MTK_SIP_SMC_AARCH_BIT\s+0x40000000',sip)
smc = (stock/'drivers/devfreq/helio-dvfsrc-v3/helio-dvfsrc-smc-control.h').read_text()
assert 'helio_dvfsrc_smc(VCOREFS_SMC_CMD_5, 0, 0, 0)' in smc
clock = (stock/'drivers/clk/mediatek/clk-mt6885.c').read_text()
assert re.search(r'TOP_MUX_DVFSRC,\s*"dvfsrc_sel",\s*dvfsrc_parents,\s*CLK_CFG_16,.*?\s8, 1, 15, CLK_CFG_UPDATE2',clock,re.S)
assert re.search(r'INFRACFG_AO_DVFSRC_CG,[^;]*?infracfg_ao_module_sw_cg_1_regs, 7, 0\)',clock)
assert re.search(r'infracfg_ao_module_sw_cg_1_regs = \{[^}]*sta_ofs = 0x94',clock)
assert '#define CLK_CFG_16 0x110' in (stock/'include/dt-bindings/clock/mt6885-clk.h').read_text()
print('PASS MT6885 firmware query, top/infra gates and both DT resource sets')
PY
for cc in gcc clang; do
    "$cc" -std=gnu11 -O2 -Wall -Wextra -Werror -no-pie -fsanitize=undefined,address \
        -fno-sanitize-recover=all -DCONFIG_MACH_MT6885 -I"$o" -I"$src" -I../mmopp test.c -o "$o/test-$cc"
    "$o/test-$cc"
done
(cd "$o"; sha256sum -c SHA256SUMS)
