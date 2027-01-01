#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Run the boot hook with simulated getprop, uname, sysfs and importer.
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{boot-completed.sh,gm30-restore,node,called}; rmdir "$tmp"' EXIT

sed -e 's,/sys/class/power_supply/mtk-gauge/gm30_restore,./node,' \
    -e 's,/system/bin/log,echo,' boot-completed.sh > "$tmp/boot-completed.sh"
cd "$tmp"
cat > gm30-restore <<'SH'
#!/bin/sh
echo called >> called
echo "rc=$STATUS" >&2
exit "$STATUS"
SH
chmod 700 gm30-restore
run() {
    local got=0 output
    : > called
    output=$(DEVICE=$1 KERNEL=$2 STATUS=$3 sh -c '
        getprop() { [ "$1" = ro.product.device ] && echo "$DEVICE"; }
        uname() { [ "$1" = -r ] && echo "$KERNEL"; }
        . ./boot-completed.sh
    ' ./boot-completed.sh) || got=$?
    [[ $got == "$3" && $(wc -l < called) == "$4" ]]
    if [[ $4 == 1 ]]; then
        [[ $output == "-t cezanne_gm30 rc=$3" ]]
    else
        [[ -z $output ]]
    fi
}
run cezanne 6.18.39-android17 0 0
touch node
run cannon 6.18.39-android17 0 0
run cezanne 4.14.357-perf 0 0
run cezanne 6.180.0 0 0
run cezanne 6.18.39-android17 0 1
run cezanne 6.18.39-android17 1 1
echo 'PASS GM30 boot hook device, kernel, opt-in, single invocation and failure reporting'
