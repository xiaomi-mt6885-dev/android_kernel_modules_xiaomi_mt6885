#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Runs host tests against the exact SCO image, without accessing adb.
set -euo pipefail
a=$(realpath "$1")
dt="$a/sco-lk/merged.dtb"
cd "$(dirname "$0")/../.."
export BTCVSD_OUT="$a/btcvsd"
for n in radio board extended combined sco sco-lk gps fm105 audio-dsp audio-dsp-lk btcvsd peripherals fgd pm pm/lvts pm/mmopp pump camera/af; do
    (cd "$a/$n"; sha256sum -c SHA256SUMS)
done
bash cezanne/charge/gm30-ksu/test.sh
python3 -B cezanne/charge/gm30-ksu/build.py --verify "$a/cezanne_gm30-v2.zip"
bash cezanne/media-heaps/test.sh
unzip -t "$a/cezanne_media_heaps-v2.zip"
for name in module.prop post-fs-data.sh boot-completed.sh; do
    unzip -p "$a/cezanne_media_heaps-v2.zip" "$name" | cmp - "cezanne/media-heaps/$name"
done
bash cezanne/charge/fgd/test.sh
python3 -B cezanne/charge/test-cycle.py --gm30-restore --dtb "$dt" --vendor-boot "$a/sco-lk/vendor_boot.img"
python3 -B cezanne/modem-test/check.py --dtb "$dt"
bash cezanne/btcvsd/test.sh "$dt"
bash cezanne/audio-dsp/test.sh "$dt"
bash cezanne/peripherals/test.sh "$a/base104.dtb" "$a/../pd096/pack/overlay.dtbo"
for cc in gcc clang; do
    echo "Host compiler $cc"
    export CC="$cc" PM_OUT="$a/host-tests/pm" LVTS_OUT="$a/host-tests/lvts"
    export MMOPP_OUT="$a/host-tests/mmopp" PUMP_OUT="$a/host-tests/pump" AF_OUT="$a/host-tests/af"
    bash cezanne/gps/test-v010.sh "$a/gps/v010"
    bash cezanne/fm/test.sh "$a/fm105/src"
    bash cezanne/pm/test.sh "$dt"
    bash cezanne/pm/mmopp/test.sh "$dt"
    bash cezanne/thermal/test-lvts.sh "$dt"
    bash cezanne/charge/pump/test.sh "$dt"
    bash cezanne/camera/af/test.sh "$dt"
done
echo "PASS J10 105 host regressions"
