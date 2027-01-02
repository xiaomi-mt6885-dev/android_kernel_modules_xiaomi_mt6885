#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
dt=$(realpath "$1")
cd "$(dirname "$0")/../.."
stock=../backups/live.dtb
o=$(realpath -m "${LVTS_OUT:-../out/j10-lvts}")/host
mkdir -p "$o"
src=../stock/drivers/misc/mediatek/thermal/mt6885
for node in /therm_ctrl@1100b000 /infracfg_ao@10001000; do
    [[ $(fdtget -d okay -t s "$dt" "$node" status) =~ ^ok(ay)?$ ]]
    for prop in compatible reg; do
        [[ $(fdtget -t bx "$dt" "$node" "$prop") == "$(fdtget -t bx "$stock" "$node" "$prop")" ]]
    done
done
[[ $(fdtget -t x "$dt" /therm_ctrl@1100b000 reg) == '0 1100b000 0 26e200' ]]
ph=$(fdtget -t x "$dt" /infracfg_ao@10001000 phandle)
[[ $(fdtget -t x "$dt" /therm_ctrl@1100b000 clocks) == "$ph c" ]]
[[ $(fdtget -t s "$dt" /therm_ctrl@1100b000 clock-names) == therm-main ]]
golden=$(fdtget -t bx "$stock" /chosen atag,devinfo | python3 -c '
import sys
data = bytes(int(i,16) for i in sys.stdin.read().split())
assert len(data) == 4 * (1 + int.from_bytes(data[:4], "little"))
print(data[(116 + 1) * 4 + 3])')
echo "PASS J10 thermal DT, clock and LK golden field ($golden)"
{
    echo 'enum lvts_sensor_enum { first }; static unsigned int g_golden_temp;'
    grep -E '^#define LVTS_ADDRESS_INDEX_1[[:space:]]' "$src/inc/tscpu_lvts_config.h"
    grep -E '^#define LVTS_COEFF_[AB]_X_1000' "$src/src/mtk_lvts_tc.c"
    sed -n '/^int lvts_raw_to_temp(/,/^}/p' "$src/src/mtk_lvts_tc.c"
    python3 - "$src/src/mtk_lvts_tc.c" <<'PY'
import re, sys
text = open(sys.argv[1]).read().split("lvts_tscpu_g_tc[LVTS_CONTROLLER_NUM] = {",1)[1].split("};",1)[0]
for key, name in (("ts_number","stock_count"), ("tc_offset","stock_offset")):
    values = re.findall(r"\."+key+r"\s*=\s*(\w+)", text)
    assert len(values) == 7
    print("static const unsigned int %s[] = {%s};" % (name,", ".join(values)))
PY
} > "$o/stock-lvts.h"
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -Wno-unused-parameter -O2 -fsanitize=undefined \
    -fno-sanitize-recover=all -I"$o" cezanne/thermal/test-lvts.c -o "$o/test-lvts"
"$o/test-lvts" "$golden"
