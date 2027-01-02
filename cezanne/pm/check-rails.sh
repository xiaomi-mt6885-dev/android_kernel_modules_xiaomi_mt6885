#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# One Cezanne rail sample. No polling, writes, IPI calls or power requests.
set -eu
sys=/sys

fail() {
    echo "inconclusive: $*" >&2
    exit 1
}

compatible=$(tr '\000' '\n' < "$sys/firmware/devicetree/base/compatible") || fail "board"
for match in xiaomi,cezanne mediatek,mt6885; do
    printf '%s\n' "$compatible" | grep -Fxq "$match" || fail "$match"
done

# Never assume a specific regulator.N enumeration order.
p1= s1= p2= s2=
for dir in "$sys"/class/regulator/regulator.*; do
    IFS= read -r name < "$dir/name" || fail "$dir/name"
    case "$name" in
        6_vbuck1) [ -z "$p1" ] || fail "duplicate $name"; p1=$dir ;;
        vsram_proc1|VSRAM_PROC1) [ -z "$s1" ] || fail "duplicate $name"; s1=$dir ;;
        6_vbuck3) [ -z "$p2" ] || fail "duplicate $name"; p2=$dir ;;
        vsram_proc2|VSRAM_PROC2) [ -z "$s2" ] || fail "duplicate $name"; s2=$dir ;;
    esac
done
[ -n "$p1" ] && [ -n "$p2" ] && [ -n "$s1" ] && [ -n "$s2" ] || fail "missing supply"

# MT6315 reports the programmed RG selector when the converter is off.
# Require hardware status in addition to the software enable bit.
active() {
    IFS= read -r state < "$1/state" || fail "$1/state"
    IFS= read -r status < "$1/status" || fail "$1/status"
    [ "$state" = enabled ] && [ "$status" = on ] || fail "$1 $state $status"
}

sample() {
    for rail in "$p1" "$s1" "$p2" "$s2"; do
        active "$rail"
        IFS= read -r uv < "$rail/microvolts" || fail "$rail/microvolts"
        active "$rail"
        case "$uv" in
            ''|0*|*[!0-9]*|????????*) fail "$rail malformed voltage" ;;
        esac
        [ "$((uv % 6250))" -eq 0 ] || fail "$rail off-grid voltage $uv"
        printf '%s\n' "$uv"
    done
}

first=$(sample) || exit 1
second=$(sample) || exit 1
[ "$first" = "$second" ] || fail "rail readings changed"
set -- $first
[ "$#" -eq 4 ] || fail "incomplete sample"
pair() {
    delta=$(($3 - $2))
    printf '%s vproc_uV=%d vsram_uV=%d delta_uV=%d\n' "$1" "$2" "$3" "$delta"
    [ "$2" -ge 600000 ] && [ "$2" -le 1120000 ] || fail "$1 VPROC range"
    [ "$delta" -ge 0 ] && [ "$delta" -le 250000 ] || fail "$1 SRAM differential"
    [ "$3" -le 1120000 ] || fail "$1 VSRAM maximum"
    # 4.14 clamps AP-controlled targets to this floor. The hybrid init
    # path reports the actual VSRAM reading, without applying that clamp.
    if [ "$3" -lt 850000 ]; then
        echo "$1 below non-hybrid target floor (850000 uV)"
    fi
}
pair PROC1-L "$1" "$2"
pair PROC2-LL-CCI "$3" "$4"
printf '10uV LL=%d/%d L=%d/%d CCI=%d/%d\n' \
    "$(($3 / 10))" "$(($4 / 10))" "$(($1 / 10))" "$(($2 / 10))" "$(($3 / 10))" "$(($4 / 10))"
echo "Two matching samples only. Tracking and MCUPM readiness remain unverified."
