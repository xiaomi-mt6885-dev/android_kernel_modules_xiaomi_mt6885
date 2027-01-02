#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Local-only checks on the deployed 105 baseline and offline 106 candidates.
set -euo pipefail
cd "$(dirname "$0")/.."
export PYTHONDONTWRITEBYTECODE=1
j=$(realpath ../../out/j10-069)
r="$j/all106"
a="$j/all105"
dt="$r/v4/merged.dtb"
export GKI_ROOT="$HOME/cannon/gki-6.18.39"
export GKI="$GKI_ROOT" TYPEC_AUDIO_BASE="$a/sco-lk" TYPEC_AUDIO_OUT="$r/typec-next"
export TOUCH_OUT="$r/touch" SIMTRAY_OUT="$r/simtray" BTCVSD_OUT="$a/btcvsd"
for d in v4 fgd simtray touch gps typec-next thermal pm multimedia/control accdet sspm bq thermal-parent seninf seninf-check dvfsrc; do
    (cd "$r/$d"; sha256sum -c SHA256SUMS)
done
python3 -B integrate/gaps106.py --check
python3 -B integrate/inventory106.py --check
python3 -B integrate/test-accept106.py
python3 -B integrate/pack106.py --base "$a/sco-lk/vendor_boot.img" \
    --overlay "$j/pd096/pack/overlay.dtbo" --artifacts "$r" --gki "$GKI" --out "$r/v4" --verify
python3 -B integrate/test106.py "$r" "$GKI"
bash charge/fgd/test.sh
python3 -B charge/test-cycle.py --gm30-restore --dtb "$dt" --vendor-boot "$r/v4/vendor_boot.img"
bash charge/gm30-ksu/v3/test.sh
python3 -B charge/gm30-ksu/v3/build.py --verify "$r/cezanne_gm30-v3.zip"
bash media-heaps/v3/test.sh
python3 -B media-heaps/v3/build.py --verify "$r/cezanne_media_heaps-v3.zip"
bash simtray/test.sh "$dt"
bash touchfeature/test.sh "$dt"
bash typec-audio/test.sh
bash accdet/test.sh
bash btcvsd/test.sh "$dt"
bash audio-dsp/test.sh "$dt"
python3 -B bt/test_btif.py
bash bt/fem/test.sh
python3 -B bt/check_dt.py "$dt"
CODEC_DT="$dt" CODEC_STOCK_DT="$HOME/cezanne/backups/live.dtb" \
    CODEC_OUT="$r/multimedia/codec" bash multimedia/codec/test.sh
bash pm/sleep/test.sh "$dt"
SSPM_OUT="$r/sspm" bash pm/sspm/test.sh "$dt"
bash pm/dvfsrc/test.sh
BQ_OUT="$r/bq" BQ_DTB="$dt" bash bq2597x/test.sh
bash thermal/mt6315/test.sh
J10_PARENT_OUT="$r/thermal-parent" bash thermal/mt6315-parent/test.sh
for cc in gcc clang; do
    echo "Host compiler $cc"
    export CC="$cc" PM_OUT="$r/host-tests/pm" LVTS_OUT="$r/host-tests/lvts"
    export MMOPP_OUT="$r/host-tests/mmopp" PUMP_OUT="$r/host-tests/pump" AF_OUT="$r/host-tests/af"
    bash gps/test-emi.sh "$r/gps/v010"
    bash gps/test-v010.sh "$r/gps/v010"
    bash pm/test.sh "$dt"
    bash pm/mmopp/test.sh "$dt"
    bash thermal/test.sh "$dt"
    bash thermal/test-lvts.sh "$dt"
    bash charge/pump/test.sh "$dt"
    bash camera/af/test.sh "$dt"
done
echo "PASS Cezanne 106 host regressions"
