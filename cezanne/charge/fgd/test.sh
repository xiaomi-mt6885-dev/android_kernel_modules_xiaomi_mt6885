#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -f "$tmp/custom.inc" "$tmp/stock.h" "$tmp/host" "$tmp/gauge.inc" "$tmp/cache.inc" "$tmp/boot.inc" "$tmp/replay.inc"; rmdir "$tmp"' EXIT
d=../../../../stock/drivers/power/supply/mediatek/battery_cezanne
sed -n '/^#define FGD_NL_\(MAGIC\|MSG_MAX_LEN\|MSG_T_HDR_LEN\) /p; /^enum Fg_daemon_cmds {/,/^};/p; /^struct fgd_nl_msg_t {/,/^};/p' "$d/mtk_battery_internal.h" > "$tmp/stock.h"
grep '^#define NETLINK_FGD ' "$d/mtk_battery.c" >> "$tmp/stock.h"
sed -n '/^int get_customized_.*(int /,/^}/p' "$d/mtk_battery_core.c" > "$tmp/custom.inc"
mtk="$d/../../../../misc/mediatek"
sed -n '/^enum boot_mode_t {/,/^};/p' "$mtk/include/mt-plat/mtk_boot_common.h" >> "$tmp/stock.h"
sed -n '/^enum daemon_cmd_int_data {/,/^};/p; /^struct fgd_cmd_param_t_7 {/,/^};/p' "$d/mtk_battery_internal.h" >> "$tmp/stock.h"
sed -n '/^bool is_kernel_power_off_charging(void)/,/^}/p' "$d/mtk_battery.c" > "$tmp/boot.inc"
python3 -B replay.py > "$tmp/replay.inc"
p=../../../kernel_device_modules-6.12/drivers/power/supply
awk '
 /^#define (UNIT_FGCURRENT|DEFAULT_R_FG|UNIT_FG_IAVG|R_VAL_TEMP_3|VOLTAGE_FULL_RANGES|ADC_PRECISE|PMIC_FG_(IAVG|CURRENT_OUT|RSTB_STATUS)|PMIC_RG_SYSTEM_INFO_CON0_ADDR|PMIC_AUXADC_ADC_OUT_FGADC_PCHR)/ {print}
 /^(static (signed int reg_to_mv_value|int (reg_to_current|j10_read_current|j10_gauge_value)|inline bool j10_rtc_soc_valid)|int j10_gauge_read)\(/ {emit=1}
 emit
 /^}/ {emit=0}
' "$p/../../../include/linux/mfd/mt6359p/registers.h" "$p/mtk_gauge.h" "$p/mt6359p-gauge.c" > "$tmp/gauge.inc"
sed -n '/^int gauge_get_property_control(/,/^}/p' "$p/mtk_battery_interface.c" > "$tmp/cache.inc"
for cc in gcc clang; do
    "$cc" -std=gnu11 -Wall -Wextra -Werror -no-pie -fsanitize=undefined,address \
        -fno-sanitize-recover=all -I"$tmp" test-cache.c -o "$tmp/host"
    "$tmp/host"
    "$cc" -std=gnu11 -Wall -Wextra -Werror -no-pie -fsanitize=undefined,address -I"$p" -I"$tmp" test.c -o "$tmp/host"
    "$tmp/host"
    "$cc" -std=gnu11 -Wall -Werror -no-pie -fsanitize=undefined,address -fno-sanitize-recover=all \
        -I"$p" -I"$tmp" test-gauge.c -o "$tmp/host"
    "$tmp/host"
    "$cc" -std=gnu11 -Wall -Wextra -Werror -no-pie -fsanitize=undefined,address -fno-sanitize-recover=all \
        -I"$p" -I"$tmp" test-boot.c -o "$tmp/host"
    "$tmp/host"
done
