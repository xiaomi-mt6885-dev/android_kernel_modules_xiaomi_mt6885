#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
for cc in gcc clang; do
    echo "$cc UBSan"
    CC=$cc bash ../../test-restore.sh
    "$cc" -std=gnu11 -Wall -Wextra -Werror -O2 -fsanitize=undefined \
        -fno-sanitize-recover=all test.c -o "$tmp/test"
    (cd "$tmp"; ./test 2> errors)
    grep -qx 'stage=other-hook-active' "$tmp/errors"
    grep -qx 'stage=readback write_rc=0 saved=362 observed=362' "$tmp/errors"
done
for script in service.sh boot-completed.sh; do
    sed -e 's,/system/bin/sh,/bin/sh,g' -e 's,/system/bin/,,g' "$script" > "$tmp/$script"
done
python3 -B build.py "$tmp/test.zip"
python3 -B build.py --verify "$tmp/test.zip"
printf x >> "$tmp/test.zip"
if python3 -B build.py --verify "$tmp/test.zip" 2>"$tmp/err"; then exit 1; fi
grep -q 'ZIP differs from fresh build' "$tmp/err"
cd "$tmp"
cat > fake <<'MOCK'
#!/bin/sh
case "${0##*/}" in
    getprop)
        case "$1" in
            persist.sys.safemode) [ ! -e safe ] && echo "$SAFE" || echo 1 ;;
            ro.product.vendor.device) echo "$VENDOR" ;;
            ro.product.device) echo "$DEVICE" ;;
            sys.boot_completed) cat boot ;;
            *) exit 1 ;;
        esac ;;
    uname) echo "$KERNEL" ;;
    gm30-restore)
        echo call >> calls
        if [ ! -e ready ]; then echo "stage=record-check rc=-2"; exit 75; fi
        echo "stage=readback rc=$STATUS"
        exit "$STATUS" ;;
    sleep)
        [ "$1" = 2 ] || exit 1
        echo slept >> slept
        case "$ACTION" in
            boot) echo 1 > boot ;;
            stop) echo 0 > boot ;;
            late) if [ "$(wc -l < slept)" = 24 ]; then touch ready; fi ;;
            disable|remove|safe) touch "$ACTION" ;;
        esac ;;
    log) echo "$*" >> logged ;;
    *) exit 1 ;;
esac
MOCK
chmod +x fake
for util in getprop uname gm30-restore sleep log; do ln -s fake "$util"; done
export PATH="$tmp:$PATH" SAFE=0 VENDOR=cezanne DEVICE=cezanne KERNEL=6.18.39-android17-6 ACTION= STATUS=0
run() {
    local rc=0
    : > calls
    : > slept
    : > logged
    sh "./$hook.sh" || rc=$?
    [[ $rc == "$1" && $(wc -l < calls) == "$2" && $(wc -l < slept) == "$3" ]]
    if [[ $# == 4 ]]; then
        grep -q "hook=$hook $4" logged
    else
        [[ ! -s logged ]]
    fi
}
for hook in service boot-completed; do
    echo 1 > boot
    VENDOR=cannon run 0 0 0
    VENDOR= DEVICE=cannon run 0 0 0
    KERNEL=4.14.357 run 0 0 0
    KERNEL=6.180.0 run 0 0 0
    SAFE=1 run 0 0 0
    for flag in disable remove safe; do
        ACTION=$flag run 0 1 1
        run 0 0 0
        unlink "$flag"
    done
    ACTION=stop run 0 1 1
    run 0 0 90 stage=boot-timeout
    echo 1 > boot
    run 1 61 60 timeout
    ACTION=late run 0 25 24 stage=readback
    VENDOR= run 0 1 0 stage=readback
    STATUS=1 run 1 1 0 stage=readback
    echo 0 > boot
    ACTION=boot run 0 1 1 stage=readback
    unlink ready
done
echo 'PASS GM30 v3 hook gates, late mount at 48s, bounded waits, fallback and verification failure'
