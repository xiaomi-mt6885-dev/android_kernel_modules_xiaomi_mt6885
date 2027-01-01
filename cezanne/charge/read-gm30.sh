#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Compare GM30 state with the vendor property without opening BMS controls.
set -eu
export LC_ALL=C
file=/mnt/vendor/nvcfg/fg/old_fg_data
fail() {
    echo "gm30: $*" >&2
    exit 1
}

read_snapshot() {
    [ "$(stat -c %s "$file")" = 216 ] || fail "unexpected record size"
    # This J10 libfgauge_gm30 uses little-endian signed 32-bit words.
    # Read both fields in one pass to avoid combining different saves.
    data=$(od -An -v -td4 "$file") || fail "cannot read record"
    set -f
    set -- $data
    [ "$#" = 54 ] && [ "$1" = 88 ] && [ "$2" = 764 ] &&
        [ "$3" = 216 ] && [ "$4" = 1 ] || fail "unknown or incomplete record"
    [ "${11}" -ge 0 ] || fail "invalid bat_cycle"
    printf 'saved_bat_cycle=%s saved_bat_cycle_ncar=%s\n' "${11}" "${53}"
}

read_log() {
    # 4.14 logs a running FGADC sample even after its boot records expire.
    # Match a complete field from the last GM30 sample. Never combine the
    # cycle number from one line with the partial discharge from another.
    dmesg | awk '
        /:fuelgauged\]MTK_BH: (\[GM3_old_data\] |\{FGADC\})/ {
            valid = 0
            if (!match($0, / bat_cycle [0-9]+ Trk\[/)) next
            split(substr($0, RSTART, RLENGTH), fields, " ")
            count = fields[2]
            if (count + 0 > 2147483647) next
            if (index($0, "[GM3_old_data]")) {
                if ($0 !~ /,ncar\[-?[0-9]+\],dlpt_sd\[-?[0-9]+\][[:space:]]*$/) next
                source = "GM3_old_data"
            } else {
                if ($0 !~ / dod_init\[[0-9]+\][[:space:]]*$/) next
                source = "FGADC"
            }
            valid = 1
        }
        END {
            if (!valid) exit 1
            printf "logged_bat_cycle=%s source=4.14-dmesg-%s\n", count, source
        }
    ' || fail "no complete GM30 sample in readable kernel log"
}

[ "$(getprop ro.product.device)" = cezanne ] || fail "not a J10"
if test -r "$file"; then
    read_snapshot
else
    case "$(uname -r)" in
        4.14.*) read_log ;;
        *) fail "snapshot unavailable" ;;
    esac
fi
printf 'fuelgauged=%s bms_property=%s\n' "$(getprop init.svc.fuelgauged)" \
    "$(getprop persist.vendor.sys.cyclecount)"
