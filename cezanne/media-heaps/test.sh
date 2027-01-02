#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
sed -e 's,/system/bin/sh,/bin/sh,g' boot-completed.sh > "$tmp/boot-completed.sh"
sed -e 's,/dev/dma_heap,./nodes,g' -e 's,/sys/class/dma_heap,./sys,g' \
    -e 's,/system/bin/,,g' -e 's/-c "$node"/-f "$node"/' post-fs-data.sh > "$tmp/post-fs-data.sh"
cd "$tmp"
mkdir -p nodes sys/{mtk_mm,mtk_mm-uncached}
for d in sys/*; do echo 247:3 > "$d/dev"; done
cat > fake <<'SH'
#!/bin/sh
case "${0##*/}" in
    getprop) if [ "$1" = ro.product.vendor.device ]; then echo "$DEVICE"; else echo "$SAFE"; fi ;;
    uname) echo "$KERNEL" ;;
    getenforce) echo "$MODE" ;;
    ls) echo "$LABEL" ;;
    stat) if [ "$2" = '%t:%T' ]; then echo "$DEVNO"; else echo "$OWNER"; fi ;;
    chown|chmod) echo "${0##*/} $*" >> changed; [ "$1" != "$FAIL" ] ;;
esac
SH
chmod +x fake
for tool in stat getprop uname getenforce ls chown chmod; do ln -s fake "$tool"; done
export PATH="$tmp:$PATH" DEVICE=cezanne KERNEL=6.18.39-android17-6 MODE=Enforcing SAFE=0
export LABEL=u:object_r:dmabuf_system_heap_device:s0 DEVNO=f7:3 OWNER=0:0:600 FAIL=
run() {
    local rc=0
    : > changed
    sh "./$hook" || rc=$?
    [[ "$rc" = "$1" && "$(wc -l < changed)" = "$2" ]]
}
hook=post-fs-data.sh
touch nodes/mtk_mm
run 0 0
ln -s mtk_mm nodes/mtk_mm-uncached
run 0 0
unlink nodes/mtk_mm-uncached
touch nodes/mtk_mm-uncached
for hook in post-fs-data.sh boot-completed.sh; do
    MODE=Permissive run 0 0
    KERNEL=4.14.357-perf run 0 0
    DEVICE=cannon run 0 0
    OWNER=1000:1006:440 run 0 0
    DEVNO=f7:4 run 0 0
    LABEL=wrong run 0 0
    SAFE=1 run 0 0
    touch disable
    run 0 0
    unlink disable
    run 0 3
    diff -u - changed <<'EXPECTED'
chmod 0400 ./nodes/mtk_mm ./nodes/mtk_mm-uncached
chown 1000:1006 ./nodes/mtk_mm ./nodes/mtk_mm-uncached
chmod 0440 ./nodes/mtk_mm ./nodes/mtk_mm-uncached
EXPECTED
    FAIL=0440 run 1 5
    tail -2 changed | grep -q 'chmod 0600'
done
echo 'PASS media heap early and late hooks, strict labels, device numbers, owner, missing, symlink and rollback'
