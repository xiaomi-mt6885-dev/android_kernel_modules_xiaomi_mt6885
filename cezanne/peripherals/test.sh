#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -f -- "$tmp"/test "$tmp"/*.dtb; rmdir "$tmp"' EXIT
for cc in gcc clang; do
  "$cc" -std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all test.c -o "$tmp/test"
  "$tmp/test"
done
j=../../../out/j10-069
base=$(realpath "${1:-$j/all105/base104.dtb}")
overlay=$(realpath "${2:-$j/pd096/pack/overlay.dtbo}")
before=$(sha256sum "$base" "$overlay")
ir=/irtx_pwm
pwm=/pwm@11006000
i2c=/i2c6@11F01000
nfc=$i2c/nxp@28
fsa=/i2c9@11CB1000/fsa4480@42
tc=/i2c5@11F00000/usb_type_c@4e/connector
v() { fdtget -tu "$dt" "$1" "$2"; }
str() { fdtget -ts "$dt" "$1" "$2"; }
check_dt() {
  ph=$(v "$pwm" phandle)
  test "$(v "$ir" pwm_ch)" = 0
  test "$(v "$ir" pwms)" = "$ph 0 26310 0"
  test "$(v /drv8846@0 pwms)" = "$ph 2 54171 0"
  test "$(str "$ir" pinctrl-names)" = 'irtx_gpio_led_default irtx_gpio_led_set'
  test "$(str "$i2c" compatible)" = mediatek,mt6873-i2c
  test "$(str /aliases i2c6)" = "$i2c"
  test "$(v "$i2c" clock-frequency)" = 400000
  test "$(str "$nfc" compatible)" = qcom,nq-nci
  test "$(v "$nfc" interrupts)" = '11 4 11 0'
  test "$(v "$nfc" qcom,nq-irq)" = "$(v /pinctrl phandle) 11 0"
  test "$(v "$nfc" qcom,nq-ven)" = "$(v /pinctrl phandle) 18 0"
  test "$(v "$nfc" qcom,nq-firm)" = "$(v /pinctrl phandle) 10 0"
  test "$(v "$nfc" qcom,nq-clkreq)" = "$(v /pinctrl phandle) 17 0"
  test "$(v "$nfc" pinctrl-0)" = "$(v "$1" phandle)"
  test "$(v "$1/pins_cmd_dat" pinmux)" = 4353
  test "$(str "$fsa" compatible)" = mediatek,fsa4480-audioswitch
  test "$(v "$fsa" reg)" = 66
  if test "$2" = graph; then
    test "$(v "$fsa/port/endpoint" remote-endpoint)" = "$(v "$tc/port/endpoint" phandle)"
    test "$(v "$tc/port/endpoint" remote-endpoint)" = "$(v "$fsa/port/endpoint" phandle)"
    fdtget -p "$dt" "$fsa" | grep -qx mode-switch
  elif fdtget -l "$dt" "$tc" | grep -qx port; then
    echo 'unexpected Type-C graph' >&2
    exit 1
  fi
}
for variant in normal graph; do
  opt=()
  if test "$variant" = graph; then opt=(--fsa); fi
  dt=$tmp/merged-$variant.dtb
  python3 -B patch_dt.py "$base" "$tmp/base-$variant.dtb" --ir --motor --nfc "${opt[@]}"
  fdtoverlay -i "$tmp/base-$variant.dtb" -o "$dt" "$overlay"
  check_dt /pinctrl/nfc_default "$variant"
  fdtoverlay -i "$base" -o "$tmp/raw.dtb" "$overlay"
  dt=$tmp/patched-$variant.dtb
  python3 -B patch_dt.py "$tmp/raw.dtb" "$dt" --ir --motor --nfc "${opt[@]}"
  check_dt /pinctrl/nfc_clk_req_active "$variant"
done
cp "$base" "$tmp/wrong.dtb"
fdtput -ts "$tmp/wrong.dtb" / compatible wrong-board
if python3 -B patch_dt.py "$tmp/wrong.dtb" "$tmp/bad.dtb" --nfc 2>/dev/null; then exit 1; fi
test ! -e "$tmp/bad.dtb"
test "$before" = "$(sha256sum "$base" "$overlay")"
echo 'DT tests passed for base/merged trees with and without FSA graph, original files unchanged'
