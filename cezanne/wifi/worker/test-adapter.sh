#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Compile just the real WMT object from the shared sources in a fresh scratch tree.
set -euo pipefail
export LC_ALL=C
here=$(realpath "$(dirname "$0")")
root=$(realpath "$here/../../..")
g=$(realpath "${GKI:-$HOME/cannon/gki-6.18.39}")
out=$(realpath -m "${WORKER_OUT:-$root/../out/j10-wifi-worker}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$out"
tree=$(mktemp -d "$out/adapter.XXXXXXXX")
axi=gen4m/os/linux/hif/axi/axi.c
mkdir -p "$tree/$(dirname "$axi")"
cp -r "$root/cannon/wifi-adaptor" "$tree/"
cp "$root/cannon/$axi" "$tree/$axi"
python3 -B "$here/stage.py" "$tree"
awk '/^static void mtk_axi_remove\(/ { in_remove=1 }
     in_remove && /mtk_wcn_wlan_unreg\(\);/ { drain=NR }
     in_remove && /axiCsrIounmap\(pdev\);/ { unmap=NR }
     in_remove && /axiFreeHifMem\(pdev\);/ { free_mem=NR }
     /^}/ { in_remove=0 }
     END {exit !(drain && drain < unmap && unmap < free_mem)}' "$tree/$axi"
cd "$tree/wifi-adaptor"
make -s -j4 -C "$g/common" O="$g/out-vendor" ARCH=arm64 LLVM=1 M="$PWD" \
    CONNAC_VER=2_0 DEVICE_MODULES_PATH="$root/kernel_device_modules-6.12" modules
diff -u "$here/exports-6.18.39.txt" <(cut -f1,2 Module.symvers | sort -k2)
modprobe --dump-modversions wmt_chrdev_wifi.ko >imports.txt
for table in "$g/out-vendor/Module.symvers" "$g/dl/kernel_aarch64_Module.symvers"; do
    awk 'NR==FNR { crc[$2]=$1; next }
        {n++}
        crc[$2]!=$1 {print "CRC mismatch", $2; bad=1}
        END {print n, "imports checked"; exit bad || !n}' "$table" imports.txt
done
echo "PASS WMT exports and AXI teardown order in $tree"
