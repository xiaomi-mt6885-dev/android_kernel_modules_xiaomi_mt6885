#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise Android's read-only parser with synthetic records on a host.
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -f "$tmp/record"; rmdir "$tmp"' EXIT
device=cezanne
readable=1
release=4.14.357-perf
log='[  119.95] (1)[1190:fuelgauged]MTK_BH: {FGADC}soc:3000 bat_cycle 124 Trk[0:0:0] dod_init[13]'
test() {
    [[ $* == '-r /mnt/vendor/nvcfg/fg/old_fg_data' && $readable == 1 ]]
}
uname() { [[ $* == -r ]] && echo "$release"; }
dmesg() { printf '%s\n' "$log"; }
getprop() {
    case $1 in
        ro.product.device) echo "$device" ;;
        init.svc.fuelgauged) echo running ;;
        persist.vendor.sys.cyclecount) echo 777 ;;
        *) return 1 ;;
    esac
}
stat() {
    [[ $* == '-c %s /mnt/vendor/nvcfg/fg/old_fg_data' ]] || return 1
    command stat -c %s "$tmp/record"
}
od() {
    [[ $* == '-An -v -td4 /mnt/vendor/nvcfg/fg/old_fg_data' ]] || return 1
    command od -An -v -td4 "$tmp/record"
}
record() {
    python3 - "$tmp/record" "$@" <<'PY'
import struct, sys
values = [88, 764, 216, 1] + [0] * 50
values[10], values[52] = 213, -1234
if len(sys.argv) > 2:
    values[int(sys.argv[2])] = int(sys.argv[3])
with open(sys.argv[1], 'wb') as f:
    f.write(struct.pack('<54i', *values))
PY
}
read_record() ( . ./read-gm30.sh )
reject() {
    if read_record >/dev/null 2>&1; then
        echo 'Accepted invalid snapshot' >&2
        exit 1
    fi
}
record
[[ $(read_record) == $'saved_bat_cycle=213 saved_bat_cycle_ncar=-1234\nfuelgauged=running bms_property=777' ]]
device=wrong
reject
device=cezanne
for size in 0 215 217; do
    truncate -s "$size" "$tmp/record"
    reject
done
for index in 0 1 2 3 10; do
    record "$index" -1
    reject
done
record 10 0
[[ $(read_record) == saved_bat_cycle=0\ * ]]
echo 'PASS GM30 signed offsets, zero cycles, independent cache, device, size and header'

# Only a missing or unreadable snapshot on J10 4.14 permits log parsing.
record 10 -1
reject
readable=0
release=6.18.39
reject
release=4.14.357
device=wrong
reject
device=cezanne
current=$log
saved='[   13.98] (1)[1190:fuelgauged]MTK_BH: [GM3_old_data] soc:3000 bat_cycle 0 Trk[0:0:0] dis[0 0 0],ncar[-850],dlpt_sd[0]'
log=$saved
[[ $(read_record) == logged_bat_cycle=0\ source=4.14-dmesg-GM3_old_data* ]]
log=$saved$'\n'$current
[[ $(read_record) == $'logged_bat_cycle=124 source=4.14-dmesg-FGADC\nfuelgauged=running bms_property=777' ]]
for log in '' 'cezanne_cycle: CRC-verified cycle_count=512' \
    "${current/fuelgauged/other}" "${current/124/-1}" "${current/124/2147483648}" \
    "${current/124/13abc}" "${saved%dlpt*}" "${current%init*}" \
    "$current"$'\n'"${saved%dlpt*}"; do
    reject
done
echo 'PASS GM30 4.14 fallback, latest sample, malformed data, unrelated messages and kernel gate'
