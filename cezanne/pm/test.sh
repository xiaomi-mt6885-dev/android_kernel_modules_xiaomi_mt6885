#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
test_dtb=$(realpath "$1")
stock=../backups/live.dtb
node=/mcupm@10300000
o=$(realpath -m "${PM_OUT:-../out/pm069}")
mkdir -p "$o/host/linux"
[[ " $(fdtget -t s "$test_dtb" / compatible) " == *" xiaomi,cezanne "* ]]
[[ " $(fdtget -t s "$test_dtb" / compatible) " == *" mediatek,mt6885 "* ]]
[[ $(fdtget -t s "$test_dtb" "$node" compatible) == mediatek,mcupm ]]
[[ $(fdtget -d okay -t s "$test_dtb" "$node" status) =~ ^ok(ay)?$ ]]
for prop in reg reg-names interrupts interrupt-names; do
    original=$(fdtget -t bx "$stock" "$node" "$prop")
    testval=$(fdtget -t bx "$test_dtb" "$node" "$prop")
    [[ "$original" == "$testval" ]]
done
echo "PASS J10 v1 resource names, ranges and interrupts match live stock DT"
for name in module of platform_device string types; do : > "$o/host/linux/$name.h"; done
export TMPDIR="$o/host"
"${CC:-cc}" -Wall -Wextra -Werror -O2 -std=gnu11 -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$o/host" cezanne/pm/test.c -o "$o/host/test"
"$o/host/test"

read -ra regs <<< "$(fdtget -t x "$test_dtb" "$node" reg)"
"${CC:-cc}" -Wall -Wextra -Werror -O2 -std=gnu11 -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$o/host" -I../stock/drivers/misc/mediatek/lpm/modules/include/mt6885 \
    cezanne/pm/test-v1.c -o "$o/host/test-v1"
"$o/host/test-v1" "${regs[@]}"

for node in /apmixed@1000c000 /mcucfg@0c530000 /topckgen@10000000 /infracfg_ao@10001000; do
    [[ $(fdtget -d okay -t s "$test_dtb" "$node" status) =~ ^ok(ay)?$ ]]
    for prop in compatible reg; do
        original=$(fdtget -t bx "$stock" "$node" "$prop")
        testval=$(fdtget -t bx "$test_dtb" "$node" "$prop")
        [[ "$original" == "$testval" ]]
    done
done
echo "PASS CPU and MCUPM clock blocks match live stock DT"
for name in io of_address sysfs; do : > "$o/host/linux/$name.h"; done
cpufreq=../stock/drivers/misc/mediatek/base/power/cpufreq_v1
# Use the stock implementation as the reference, including its integer rounding.
{
    sed -n '/^#define _BITMASK_(/,+3p' "$cpufreq/inc/mtk_cpufreq_internal.h"
    sed -n '/^static unsigned int pll_to_clk(/,/^unsigned int get_cur_phy_freq(/{ /^unsigned int get_cur_phy_freq(/!p; }' \
        "$cpufreq/src/mach/mt6885/mtk_cpufreq_platform.c"
} > "$o/host/stock-freq.h"
"${CC:-cc}" -Wall -Wextra -Werror -Wno-unused-parameter -O2 -std=gnu11 \
    -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$o/host" cezanne/pm/test-cpufreq.c -o "$o/host/test-cpufreq"
"$o/host/test-cpufreq"

node=/dvfsp@0011bc00
for prop in compatible reg state change_flag; do
    [[ $(fdtget -t bx "$test_dtb" "$node" "$prop") == "$(fdtget -t bx "$stock" "$node" "$prop")" ]]
done
[[ $(fdtget -d okay -t s "$test_dtb" "$node" status) =~ ^ok(ay)?$ ]]
[[ $(fdtget -t x "$test_dtb" "$node" reg) == "0 11bc00 0 1400 0 11bc00 0 1400" ]]
[[ $(fdtget -t x "$test_dtb" "$node" state) == 1 ]]
[[ $(fdtget -t x "$test_dtb" "$node" change_flag) == 0 ]]
defconfig=../stock/arch/arm64/configs/cezanne_user_defconfig
grep -Fxq CONFIG_MTK_TINYSYS_MCUPM_SUPPORT=y "$defconfig"
if grep -Eq '^CONFIG_MTK_CPU_MSSV=[ym]' "$defconfig"; then
    echo "MSSV command IDs differ" >&2
    exit 1
fi
# The LK tag is populated at boot. Use only its count and segment byte.
read -r words segment < <(fdtget -t bx "$stock" /chosen atag,devinfo | python3 -c '
import sys
tag = bytes(int(w, 16) for w in sys.stdin.read().split())
count = int.from_bytes(tag[:4], "little")
assert count >= 8 and len(tag) == (1 + count) * 4
print(count, tag[32])')
: > "$o/host/linux/unaligned.h"
mach="$cpufreq/src/mach/mt6885"
{
    sed -n '/^enum mt_cpu_dvfs_id {/,/^};/p; /^enum cpu_level {/,/^};/p' "$mach/mtk_cpufreq_config.h"
    sed -n '/^struct cpu_dvfs_log {/,/^};/p' "$cpufreq/src/mtk_cpufreq_hybrid.h"
    sed -n '/^enum cpu_dvfs_ipi_type {/,/^};/p; /^struct cdvfs_data {/,/^};/p' "$cpufreq/src/mtk_cpufreq_hybrid.h"
    grep -E '^#define (DVFS_LOG_NUM|ENTRY_EACH_LOG|REPORT_IDLE_FREQ|MAX_DIFF_VSRAM_VPROC|MIN_VPROC_VOLT|MAX_VPROC_VOLT|MAX_VSRAM_VOLT)[[:space:]]' "$mach/mtk_cpufreq_platform.h"
    grep -E '^#define OFFS_CCI_TBL_S[[:space:]]' "$cpufreq/src/mtk_cpufreq_hybrid.c"
    sed -n '/^#define OFFS_LOG_S/,/^#endif/p' "$cpufreq/src/mtk_cpufreq_hybrid.c"
    grep -E '^#define (PIN_S_MSG_SIZE_CPU_DVFS|PIN_R_MSG_SIZE_CPU_DVFS)[[:space:]]' ../stock/drivers/misc/mediatek/mcupm/mt6885/mcupm_ipi_table.h
    sed -n '/^#define NR_FREQ/,$p' "$mach/mtk_cpufreq_opp_pv_table.h"
    sed -n '/^unsigned int _mt_cpufreq_get_cpu_level(/,/^}/p' "$mach/mtk_cpufreq_platform.c"
    sed -n '/^void cpuhvfs_pvt_tbl_create(/,/^}/p' "$cpufreq/src/mtk_cpufreq_hybrid.c"
    grep '^#define CPUFREQ_RELATION_L ' ../stock/include/linux/cpufreq.h
    sed -n '/^int _search_available_freq_idx(/,/^}/p' "$cpufreq/src/mtk_cpufreq_main.c"
    python3 - "$mach/mtk_cpufreq_opp_table.h" <<'PY'
import re, sys
text = open(sys.argv[1], encoding="utf-8").read()
for name, op, groups in (("khz", "FREQ", ("LL","L","CCI")), ("10uv", "VOLT", ("VPROC1","VPROC2","VPROC3"))):
    print("static const u32 stock_" + name + "[3][16] = {")
    for domain in groups:
        rows = dict(re.findall(r"#define\s+CPU_DVFS_" + op + r"(\d+)_" + domain + r"_6885T\s+(\d+)", text))
        print("{" + ", ".join(rows[str(i)] for i in range(16)) + "},")
    print("};")
PY
} > "$o/host/stock-dvfs.h"
"${CC:-cc}" -Wall -Wextra -Werror -Wno-unused-parameter -O2 -std=gnu11 \
    -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$o/host" cezanne/pm/test-dvfs.c -o "$o/host/test-dvfs"
"$o/host/test-dvfs" "$words" "$segment"

# Protect the stock idle gate while the MCUPM owner is absent. Changing
# compatible alone would let PSCI probe before vendor modules are loaded.
for node in /cpupm-sysram@0011b000 /mcusys-ctrl@0c53a000; do
    for prop in compatible reg; do
        original=$(fdtget -t bx "$stock" "$node" "$prop")
        testval=$(fdtget -t bx "$test_dtb" "$node" "$prop")
        [[ "$original" == "$testval" ]]
    done
done
idle=/cpus/idle-states
[[ $(fdtget -t s "$test_dtb" "$idle" entry-method) == arm,psci ]]
for state in cpuoff_l cpuoff_b clusteroff_l clusteroff_b mcusysoff; do
    node=$idle/$state
    [[ $(fdtget -t s "$test_dtb" "$node" compatible) == mediatek,idle-state ]]
    for prop in arm,psci-suspend-param entry-latency-us exit-latency-us min-residency-us local-timer-stop; do
        original=$(fdtget -t x "$stock" "$node" "$prop")
        testval=$(fdtget -t x "$test_dtb" "$node" "$prop")
        [[ "$original" == "$testval" ]]
    done
done
mcusys=$(fdtget -t x "$test_dtb" "$idle/mcusysoff" phandle)
for cluster in 0 1; do
    if [[ "$cluster" == 0 ]]; then suffix=l; else suffix=b; fi
    cpuoff=$(fdtget -t x "$test_dtb" "$idle/cpuoff_$suffix" phandle)
    clusteroff=$(fdtget -t x "$test_dtb" "$idle/clusteroff_$suffix" phandle)
    for core in 0 1 2 3; do
        node=/cpus/cpu@${cluster}0${core}
        [[ $(fdtget -t s "$test_dtb" "$node" enable-method) == psci ]]
        [[ $(fdtget -t x "$test_dtb" "$node" cpu-idle-states) == "$cpuoff $clusteroff $mcusys" ]]
        cpu=$(fdtget -t x "$test_dtb" "$node" phandle)
        [[ $(fdtget -t x "$test_dtb" "/cpus/cpu-map/cluster$cluster/core$core" cpu) == "$cpu" ]]
    done
done
echo "PASS both CPU PM resources, all five MTK-only idle states and 4+4 CPU references"

# Stock CPU_LEVEL_2 assigns LL and CCI to PROC2, L to PROC1.
for rail in 1 2; do
    if [[ "$rail" == 1 ]]; then buck=6_vbuck1; else buck=6_vbuck3; fi
    node=/spmi@10027000/mt6315@6/mt6315_6_regulator/$buck
    [[ $(fdtget -t s "$test_dtb" "$node" regulator-name) == "$buck" ]]
    phandle=$(fdtget -t x "$test_dtb" "$node" phandle)
    [[ $(fdtget -t x "$test_dtb" /dvfsp@0011bc00 "proc$rail-supply") == "$phandle" ]]
    node=/pwrap@10026000/mt6359-pmic/mt6359regulator/ldo_vsram_proc$rail
    [[ $(fdtget -t s "$test_dtb" "$node" regulator-name) == "vsram_proc$rail" ]]
done
echo "PASS MT6315 PROC1/PROC2 supply links and MT6359P VSRAM names"
bash cezanne/pm/test-rails.sh "$o/host"

for node in /pwrap@10026000 /spmi@10027000 /spmi@10027000/mt6315@6; do
    [[ $(fdtget -d okay -t s "$test_dtb" "$node" status) =~ ^ok(ay)?$ ]]
    for prop in compatible reg; do
        [[ $(fdtget -t bx "$test_dtb" "$node" "$prop") == "$(fdtget -t bx "$stock" "$node" "$prop")" ]]
    done
done
vendor=kernel_device_modules-6.12/include/linux
"${CC:-cc}" -Wall -Wextra -Werror -O2 -std=gnu11 -fsanitize=undefined -fno-sanitize-recover=all \
    -I"$o/host" -I"$vendor/regulator" -I"$vendor/mfd/mt6359p" \
    cezanne/pm/test-railmon.c -o "$o/host/test-railmon"
"$o/host/test-railmon"
