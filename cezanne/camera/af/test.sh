#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
dt=$(realpath "$1")
cd "$(dirname "$0")/../../.."
o=$(realpath -m "${AF_OUT:-../out/j10-af}")/host
src=../stock/drivers/misc/mediatek/lens
stock=../backups/live.dtb
code=cezanne/camera/af
mkdir -p "$o"
export TMPDIR="$o"
for x in xiaomi,cezanne mediatek,mt6885; do
    [[ " $(fdtget -ts "$dt" / compatible) " == *" $x "* ]]
done
fan=/i2c7@11D03000/onsemi,ldo@35
hw=/camera_af_hw_node
[[ $(fdtget -ts "$dt" "$hw" compatible) == mediatek,camera_af_lens ]]
[[ $(fdtget -ts "$dt" "$fan" compatible) == onsemi,fan53870 ]]
[[ $(fdtget -tx "$dt" "$fan" reg) == 35 ]]
for side in main sub2; do
    if [[ $side == main ]]; then
        bus=/i2c2@11D01000; node=$bus/camera_main_af@18; supply=vcamwaf; id=6
    else
        bus=/i2c8@11D04000; node=$bus/camera_sub_two_af@18; supply=vcamtaf; id=5
    fi
    compat=${node##*/}
    rail=$fan/on,fan53870@$id
    for d in "$dt" "$stock"; do
        for n in "$bus" "$node" "$hw" "$fan" "$rail"; do
            [[ $(fdtget -d okay -ts "$d" "$n" status) =~ ^ok(ay)?$ ]]
        done
        [[ $(fdtget -tx "$d" "$node" reg) == 18 ]]
        [[ $(fdtget -ts "$d" "$node" compatible) == "mediatek,${compat%@*}" ]] || exit 1
        [[ $(fdtget -tx "$d" "$hw" "$supply-supply") == "$(fdtget -tx "$d" "$rail" phandle)" ]]
        [[ $(fdtget -ts "$d" "$rail" regulator-name) == "fan53870-l$((id + 1))" ]]
        [[ $(fdtget -tu "$d" "$rail" init-voltage) == 2800000 ]]
        [[ $(fdtget -thu "$d" "$rail" offset) == "$id" ]]
    done
    grep -Fq "regulator_get(lens_device, \"$supply\");" "$src/$side/${side}_lens.c"
    # Build four independent references from the original source functions.
    h="$src/$side/inc/lens_info.h"
    {
        grep -E '^#define (AF_MAGIC|STRUCT_MOTOR_NAME|AFDRV_DW9714AF|AFDRV_DW9800AF|AFIOC_(G_MOTORINFO|T_MOVETO|T_SETINFPOS|T_SETMACROPOS|S_SETDRVNAME|S_SETPOWERDOWN|S_SETPOWERCTRL|S_SETDRVINIT|G_GETDRVNAME)) ' "$h"
        sed -n '/^struct stAF_MotorInfo {/,/^};/p; /^struct stAF_MotorName {/,/^};/p' "$h"
    } > "$o/$side-abi.h"
done
diff -u "$o/main-abi.h" "$o/sub2-abi.h"
echo "PASS 4.14 MAINAF and SUB2AF ABI, addresses, FAN L6/L7 rails and supplies"
sed -n '/^static enum af_model af_model_id(/,/^}/p; /^static int af_open(/,/^}/p; /^static int af_release(/,/^}/p; /^static long af_call(/,/^}/p; /^static long af_ioctl(/,/^}/p; /^static int af_sleep(/,/^}/p; /^static int af_wake(/,/^}/p' "$code/j10-af.c" > "$o/handlers.h"
flags=(-funsigned-char -Wall -Wextra -Werror -Wno-unused-parameter -Wno-pointer-sign -std=gnu11 -O2
    -fsanitize=undefined -fno-sanitize-recover=all -I"$o" -I"$code" -I"$code/..")
objects=()
for side in main sub2; do
    for model in DW9714AF DW9800AF; do
        name=${side}_${model}
        f="$src/$side/common/${model,,}/$model.c"
        {
            echo '#include "reference.h"'
            grep '^#define AF_\(I2C_SLAVE_ADDR\|NO_NOISE_POSITION_CODE\)' "$f"
            sed -n '/^static struct i2c_client \*g_pstAF_I2Cclient;/,/^static inline int getAFInfo(/{ /^static inline int getAFInfo(/!p; }; /^static int init.*(void)/,/^static inline int setAFInf(/{ /^static inline int setAFInf(/!p; }; /^int DW.*_Release/,/^}/p' "$f"
            echo "void $name(int position) {"
            echo 'int open = 1; struct i2c_client client = {0};'
            echo 'g_pstAF_I2Cclient = &client; g_pAF_Opened = &open; g_u4CurrPosition = 0;'
            echo '(void)g_pAF_SpinLock; (void)g_u4AF_INF; (void)g_u4AF_MACRO;'
            [[ $model == DW9714AF ]] && echo 'assert(initAF() == 0);'
            echo 'assert(!moveAF(position));'
            release=$(sed -n -E 's/^int (DW[^ (]*_Release[^ (]*)\(.*/\1/p' "$f")
            echo "assert(!$release(NULL, NULL)); }"
        } > "$o/$name.c"
        "${CC:-cc}" "${flags[@]}" -c "$o/$name.c" -o "$o/$name.o"
        objects+=("$o/$name.o")
    done
done
"${CC:-cc}" "${flags[@]}" "$code/test.c" "${objects[@]}" -o "$o/test"
"$o/test"
