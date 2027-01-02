#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
for h in service.sh boot-completed.sh; do
    sed -e 's,/sys/class/power_supply,./psy,g' \
        -e 's,/mnt/vendor/nvcfg/fg/old_fg_data,./record,g' \
        -e 's,/system/bin/log,echo,g' -e 's,/system/bin/sh,/bin/sh,g' "$h" > "$tmp/$h"
done
cd "$tmp"
mkdir -p psy/{battery,mtk-gauge}
cat > gm30-restore <<'SH'
#!/bin/sh
echo called >> called
echo "rc=$STATUS" >&2
[ "$STATUS" = 0 ] && echo 362 > psy/battery/cycle_count
exit "$STATUS"
SH
cat > getprop <<'SH'
#!/bin/sh
case "$1" in
    ro.product.device) echo "$DEVICE" ;;
    sys.boot_completed) cat boot ;;
    persist.sys.safemode) echo "$SAFE" ;;
esac
SH
echo -e '#!/bin/sh\necho "$KERNEL"' > uname
cat > sleep <<'SH'
#!/bin/sh
echo "$1" >> slept
case "$ACTION" in
    ready) touch record ;;
    boot) echo 1 > boot ;;
    disable) touch disable ;;
esac
SH
chmod 700 gm30-restore sleep getprop uname
export PATH="$tmp:$PATH" DEVICE=cezanne KERNEL=6.18.39-android17 STATUS=0 SAFE=0 ACTION=
hook=boot-completed.sh
run() {
    local got=0 output
    : > called
    : > slept
    output=$(sh "./$hook") || got=$?
    [[ $got == "$1" && $(wc -l < called) == "$2" && $(wc -l < slept) == "$3" ]]
    if [[ $2 == 1 ]]; then [[ $output == "-t cezanne_gm30 rc=$1" ]]; fi
}
echo 1 > boot
DEVICE=cannon run 0 0 0
KERNEL=4.14.357-perf run 0 0 0
KERNEL=6.180.0 run 0 0 0
SAFE=1 run 0 0 0
run 0 0 10
touch psy/mtk-gauge/gm30_restore
ACTION=disable run 0 0 1
rm disable
ACTION=ready run 0 1 1
run 0 0 0
echo 0 > psy/battery/cycle_count
run 0 0 0
rm psy/battery/cycle_count
STATUS=1 run 1 1 0
hook=service.sh
echo 0 > boot
run 0 0 90
ACTION=boot run 0 1 2
run 0 0 1
touch remove
run 0 0 0
echo 'PASS GM30 boot gates, timeout, late mounts, service fallback, disabled state and single import'
