#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
for cc in gcc clang; do
    "$cc" -std=c11 -Wall -Wextra -Werror -O2 test.c -o "$tmp/test"
    "$tmp/test" 2> "$tmp/rejections"
    [[ $(grep -cx 'Rollback stopped for /dev/dma_heap/mtk_mm-uncached' "$tmp/rejections") == 2 ]]
done
for file in post-fs-data.sh service.sh boot-completed.sh apply.sh; do
    sed -e 's,/system/bin/sh,/bin/sh,g' -e 's,/system/bin/,,g' "$file" > "$tmp/$file"
done
./build.py "$tmp/module.zip"
./build.py --verify "$tmp/module.zip"
printf x >> "$tmp/module.zip"
if ./build.py --verify "$tmp/module.zip" 2> "$tmp/err"; then exit 1; fi
grep -q 'ZIP differs from fresh build' "$tmp/err"
cd "$tmp"
cat > fake <<'SH'
#!/bin/sh
case "${0##*/}" in
    getprop)
        case "$1" in
            persist.sys.safemode) [ ! -e safe ] && echo "$SAFE" || echo 1 ;;
            ro.product.vendor.device) echo "$DEVICE" ;;
            *) exit 1 ;;
        esac ;;
    uname) echo "$KERNEL" ;;
    getenforce) echo "$MODE" ;;
    heap-permissions)
        echo run >> calls
        if [ -f ready ]; then exit 0; fi
        exit "$STATUS" ;;
    sleep)
        [ "$1" = 1 ] || exit 1
        echo slept >> slept
        [ -z "$ACTION" ] || touch "$ACTION" ;;
    log) echo "$*" >> logged ;;
    *) exit 1 ;;
esac
SH
chmod +x fake
for util in getprop uname getenforce heap-permissions sleep log; do ln -s fake "$util"; done
export PATH="$tmp:$PATH" SAFE=0 DEVICE=cezanne KERNEL=6.18.39-android17-6 MODE=Enforcing ACTION= STATUS=0
run() {
    local rc=0
    : > calls
    : > slept
    : > logged
    sh "./$hook.sh" || rc=$?
    [[ $rc == "$1" && $(wc -l < calls) == "$2" && $(wc -l < slept) == "$3" ]]
    if [[ $# == 4 ]]; then
        [[ $(cat logged) == "-t cezanne_media_heaps stage=$hook rc=$4" ]]
    else
        [[ ! -s logged ]]
    fi
}
for hook in post-fs-data service boot-completed; do
    for f in disable remove; do
        touch "$f"
        run 0 0 0
        unlink "$f"
    done
    SAFE=1 run 0 0 0
    MODE=Permissive run 0 0 0
    KERNEL=4.14.357-perf run 0 0 0
    KERNEL=6.18.39-android16-6 run 0 0 0
    DEVICE=cannon run 0 0 0
    run 0 1 0 0
    STATUS=1 run 1 1 0 1
    STATUS=2 run 0 1 0 2
    if [[ $hook == service ]]; then
        STATUS=75 run 0 6 5 75
        for f in disable remove safe; do
            ACTION=$f STATUS=75 run 0 1 1
            unlink "$f"
        done
        ACTION=ready STATUS=75 run 0 2 1 0
        unlink ready
    else
        STATUS=75 run 0 1 0 75
    fi
done
echo "PASS media heap hooks, boot guards, timeouts, late device, ZIP rebuild and corruption rejection"
