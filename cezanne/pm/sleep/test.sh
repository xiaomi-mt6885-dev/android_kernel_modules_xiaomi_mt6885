#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
(( $# )) || { echo "Pass a merged ACK DTB" >&2; exit 2; }
cd "$(dirname "$0")/../../.."
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${J10_SLEEP_OUT:-../out/j10-069/all106/pm}")/host
src=cezanne/pm/sleep
mkdir -p "$o"
export TMPDIR="$o"
for dt in "$@"; do
    for board in xiaomi,cezanne mediatek,mt6885; do
        [[ " $(fdtget -ts "$dt" / compatible) " == *" $board "* ]]
    done
    echo "PASS J10 $dt"
done
for k in CONFIG_SUSPEND CONFIG_PM_SLEEP CONFIG_TRACEPOINTS; do
    grep -Fxq "$k=y" "$g/out/.config"
done
s=$g/common/kernel/power/suspend.c
for op in freeze_processes suspend_enter machine_suspend; do
    grep -Fq "trace_suspend_resume(TPS(\"$op\")" "$s"
done
for op in dpm_prepare dpm_suspend dpm_suspend_late dpm_suspend_noirq; do
    grep -Fq "trace_suspend_resume(TPS(\"$op\"), state.event, true)" "$g/common/drivers/base/power/main.c"
done
grep -Fq 'pm_notifier_call_chain_robust(PM_SUSPEND_PREPARE, PM_POST_SUSPEND)' "$s"
grep -Fq '[TK_OFFS_BOOT]' "$g/common/kernel/time/timekeeping.c"
{
    grep -E '^#define PM_SUSPEND_(TO_IDLE|STANDBY|MEM|PREPARE)[[:space:]]|^#define PM_POST_SUSPEND[[:space:]]' "$g/common/include/linux/suspend.h"
    grep -E '^#define PM_EVENT_SUSPEND[[:space:]]' "$g/common/include/linux/pm.h"
} > "$o/events.h"
sed '/^#include /d' "$src/j10-sleep.c" > "$o/driver.inc"
sed -n '/^static ssize_t last_suspend_time_show(/,/^}/p' ../stock/kernel/power/wakeup_reason.c > "$o/stock.inc"
for cc in gcc clang; do
    "$cc" -I"$o" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
        -fsanitize=undefined -fno-sanitize-recover=all "$src/test.c" -o "$o/test-$cc"
    echo "$cc UBSan"
    "$o/test-$cc"
done
