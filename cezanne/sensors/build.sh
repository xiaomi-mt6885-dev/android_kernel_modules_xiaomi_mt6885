#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
root=$(realpath "$src/../../..")
g=${GKI:-$HOME/cannon/gki-6.18.39}
out=$(realpath -m "${SENSORS_OUT:-$root/out/j10-069/sensors076}")
stock=${STOCK:-$root/stock}
b=$out/build
mkdir -p "$b" "$out/ko"
cp "$stock/drivers/misc/mediatek/sensor/2.0/core/"{hf_manager.c,hf_manager.h,hf_sensor_io.h,hf_sensor_type.h} "$b/"
cp "$stock/drivers/misc/mediatek/scp/mt6885/scp_reservedmem_define.h" "$b/"
cp "$stock/drivers/misc/mediatek/scp/mt6885/"{scp_mbox_layout.h,scp_ipi_table.h,scp_ipi_wrapper.h} "$b/"
cp "$stock/drivers/misc/mediatek/sensor/2.0/mtk_nanohub/mtk_nanohub.h" "$b/"
cp "$stock/drivers/misc/mediatek/sensor/2.0/mtk_nanohub/nanohub/comms.c" "$b/"
cp "$stock/include/dt-bindings/clock/mt6885-clk.h" "$b/"
cp "$stock/drivers/misc/mediatek/scp/mt6885/scp_reg.h" "$b/"
cp "$stock/drivers/misc/mediatek/scp/v02/scp_logger.c" "$b/"
cp "$stock/drivers/misc/mediatek/scp/mt6885/"{scp_dvfs.c,scp_dvfs.h} "$b/"
cp "$stock/drivers/clk/mediatek/clk-fmeter-mt6885.c" "$b/"
cp "$stock/drivers/misc/mediatek/scp/mt6885/scp_feature_define.h" "$b/"
cp "$stock/drivers/misc/mediatek/pmic/mt6359p/v1/"{pmic.c,pmic_lp_api.c,regulator_codegen.c} "$b/"
cp "$stock/drivers/misc/mediatek/pmic/include/mt6359p/mtk_pmic_api_buck.h" "$b/"
cp "$src"/j10-nanohub.[ch] "$b/"
cp "$src"/j10-scp-*.[ch] "$b/"
cp "$src"/j10-scp-platform.c "$b/j10-scp-power-test.c"
(
    cd "$b"
    sha256sum -c "$src/stock.sha256"
    python3 "$src/pins.py" > j10-pins.h
    patch --batch --fuzz=0 -p1 < "$src/hf-manager-6.18.patch"
    cat > Kbuild <<'KBUILD'
obj-m += hf_manager.o j10-scp-memory.o j10-scp-hub.o j10-scp-core.o j10-nanohub.o j10-scp-platform.o j10-scp-power-test.o j10-scp-owner.o
CFLAGS_j10-scp-power-test.o += -DJ10_POWER_TEST
CFLAGS_j10-scp-memory.o += -DCONFIG_MTK_VOW_SUPPORT -DCONFIG_MTK_VOW_BARGE_IN_SUPPORT
KBUILD
)
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
# Keep the build ID independent of the per-test staging directory.
export KCFLAGS="${KCFLAGS:-} -fdebug-compilation-dir=."
make -s -C "$g/common" O="$g/out" M="$b" ARCH=arm64 LLVM=1 W=1 modules
for mod in hf_manager j10-scp-memory j10-scp-hub j10-scp-core j10-nanohub j10-scp-platform j10-scp-power-test j10-scp-owner; do
    ko=$out/ko/$mod.ko
    llvm-strip --strip-debug -o "$ko" "$b/$mod.ko"
    modinfo -F vermagic "$ko"
    for symbols in "$g/out/Module.symvers" "${EXTRA_SYMVERS:-}"; do
        [ -n "$symbols" ] || continue
        modprobe --dump-modversions "$ko" | awk '
          FILENAME==ARGV[1] {crc[$2]=$1; next}
          FILENAME==ARGV[2] && $2 ~ /^(scp_get_reserve_mem_(phys|virt|size)|j10_scp_hub_(start|stop|configure|irq|read|drain)|j10_scp_core_(start|stop|calibrate|sleep)|j10_nanohub_(start|stop|sleep)|j10_scp_chre_(write|consumed)|mtk_nanohub_ipi_sync|hf_manager_(create|destroy)|hf_device_(register|unregister))$/ {
              if ($2 in crc) {print "GKI export collision", $2; failed=1}
              crc[$2]=$1; next
          }
          FILENAME==ARGV[2] {next}
          {n++}
          crc[$2]!=$1 {print "CRC mismatch", $2, $1, crc[$2]; failed=1}
          END {print n, "symbol versions checked against", ARGV[1]; exit failed || !n}' "$symbols" "$b/Module.symvers" -
    done
done
( cd "$out"; sha256sum ko/{hf_manager,j10-scp-memory,j10-scp-hub,j10-scp-core,j10-nanohub,j10-scp-platform,j10-scp-power-test,j10-scp-owner}.ko > SHA256SUMS; cat SHA256SUMS )
