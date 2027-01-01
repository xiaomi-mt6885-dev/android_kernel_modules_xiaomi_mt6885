#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Build the unpatched J10 boot / vendor_boot pair. See build-v4.md.
set -euo pipefail
cd "$(dirname "$0")/.."

GKI=$(realpath -e "${GKI:-$HOME/cannon/gki-6.18.39}")
BACKUPS=$(realpath -e "${BACKUPS:-../backups}")
export GKI BACKUPS PYTHONDONTWRITEBYTECODE=1
export PATH="$GKI/toolchain/clang-r596125/bin:$PATH"

if [[ ${J10_RADIO_CORE:-0} == 1 ]]; then
    J10_REGDB_DEB=$(realpath -e "${J10_REGDB_DEB:?Supply the wireless-regdb .deb from cezanne/wifi/CORE.md}")
fi

# Check local inputs before starting the vendor build.
for file in "$GKI"/{common/Makefile,dl/Image.gz,toolchain/clang-r596125/bin/clang} \
            "$GKI"/{out,out-vendor}/{.config,Module.symvers} \
            "$GKI"/modules/gki-ko/ack-helpers/{Module.symvers,drm_{display,dma}_helper.ko,kfifo_buf.ko,industrialio-triggered-buffer.ko} \
            "$BACKUPS"/{official.img,dtbo.img,fstab.emmc,fstab.mt6885,fstab.mt6889} \
            "$BACKUPS"/{cs35l41-dsp1-spk-prot.{bin,wmfw},RCV-cs35l41-dsp1-spk-prot.bin} \
            "$BACKUPS"/{aw8697_haptic.bin,aw8697_rtp_1.bin,goodix_gt9896_{cfg,fw}_J10.bin} \
            cannon/firmware/valhall-1691526.wa; do
    [[ -s "$file" ]] || { echo "Missing input $file" >&2; exit 1; }
done
sha256sum -c cezanne/{fingerprint,akm}/sources.sha256

# The helper builds copy and patch sources in place. Never reuse an old tree.
if [[ -n "${OUT:-}" ]]; then
    OUT=$(realpath -m "$OUT")
    if [[ "$OUT" == "$PWD/kernel_device_modules-6.12/"* ]]; then
        echo "OUT cannot be inside the vendor source tree" >&2
        exit 1
    fi
    mkdir -p "$(dirname "$OUT")"
    mkdir "$OUT"
else
    mkdir -p ../out
    OUT=$(mktemp -d "$(realpath ../out)/j10-v4.XXXXXXXX")
fi
export OUT MD_OUT="$OUT/modem"
echo "Building J10 in $OUT"

# power.sh needs the vendor copy and fingerprint needs the DRM symbols.
bash cezanne/graphics.sh
bash cezanne/build.sh
bash cezanne/reboot/stage.sh
mv "$OUT/v4-current" "$OUT/v4-base"
bash cezanne/spi/build.sh
bash cezanne/fingerprint/build.sh
bash cezanne/akm/build.sh
bash cezanne/conn-clock.sh
BTIF_OUT="$OUT/btif" bash cezanne/bt/build-btif.sh
cp "$OUT/btif/ko/"{j10-btif-clock,btif_drv}.ko "$OUT/ko/"
radio_args=()
if [[ ${J10_GPS_MEMORY:-0} == 1 ]]; then
    radio_args+=(--gps-memory)
fi
if [[ ${J10_RADIO_CORE:-0} == 1 ]]; then
    REGDB_OUT="$OUT/regdb" bash cezanne/wifi/stage-regdb.sh "$J10_REGDB_DEB"
    RADIO_CORE_OUT="$OUT/radio-core" bash cezanne/wifi/build-core.sh
    cp "$OUT/radio-core/ko/"{rfkill,cfg80211,bluetooth}.ko "$OUT/ko/"
    radio_args+=(--radio-core)
fi
# Opt in while system suspend and calibration remain under test.
sensor_args=()
if [[ ${J10_SENSOR_HUB:-0} == 1 ]]; then
    SENSORS_OUT="$OUT/sensors" bash cezanne/sensors/build.sh
    cp "$OUT/sensors/ko/"{hf_manager,j10-scp-memory,j10-scp-hub,j10-scp-core,j10-nanohub,j10-scp-owner}.ko "$OUT/ko/"
    sensor_args+=(--sensor-hub)
fi
CAMERA_OUT="$OUT/camera" bash cezanne/camera/build.sh
bash cezanne/modem.sh
power_args=()
if [[ ${J10_FIXED_PD:-0} == 1 ]]; then
    PD_OUT="$OUT/fixed-pd" bash cezanne/charge/pd/build.sh
    cp "$OUT/fixed-pd/ko/"{mt6360_charger,j10-tcpm,j10-micharge}.ko "$OUT/ko/"
    power_args+=(--fixed-pd)
fi
if [[ ${J10_GM30_RESTORE:-0} == 1 ]]; then
    power_args+=(--gm30-restore)
fi
if [[ ${J10_BOARD_TEMP:-0} == 1 ]]; then
    BOARD_TEMP_OUT="$OUT/board-temp" bash cezanne/thermal/build.sh
    cp "$OUT/board-temp/j10-board-temp.ko" "$OUT/ko/"
    power_args+=(--board-temp)
fi
if [[ ${J10_TORCH:-0} == 1 ]]; then
    TORCH_OUT="$OUT/torch" bash cezanne/torch/build.sh
    cp "$OUT/torch/j10-torch.ko" "$OUT/ko/"
    power_args+=(--torch)
fi

# Use the SPI1 regulator and the ISEE variant built together with Goodix.
cp "$OUT/spi067/ko/"{mt6360-regulator,j10-spi1}.ko "$OUT/ko/"
cp "$OUT/fp068/ko/"{isee,j10-goodix}.ko "$OUT/ko/"
cp "$OUT/camera/cez-fan53870.ko" "$OUT/ko/"
cp "$OUT/akm068/ko/j10-akm09970.ko" "$OUT/ko/"
python3 -B cezanne/pack.py "$GKI" "$OUT" "$BACKUPS" \
    --peripherals --goodix --hall --fan53870 --conn-clock --btif "${radio_args[@]}" --scp-supply "${sensor_args[@]}" --imx682 --reboot "${power_args[@]}" --modem "$MD_OUT/ko"
if [[ ${J10_BOARD_TEMP:-0} == 1 ]]; then
    bash cezanne/thermal/test.sh "$OUT/merged.dtb"
fi
(
    cd "$OUT"
    sha256sum v4-current/{boot,vendor_boot}.img merged.dtb > SHA256SUMS
    sha256sum -c SHA256SUMS
)
echo "Unpatched J10 v4 images in $OUT/v4-current"
