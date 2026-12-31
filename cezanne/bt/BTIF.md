# J10 BTIF transport

From the modules root, use the prepared arm64 ACK tree with `out` and
`out-vendor` symbol tables. The script builds the tracked MediaTek BTIF
sources and `j10-btif-clock.c` independently of Wi-Fi and the upper BT driver.
Set `BT_DTB` to check a merged J10 tree before compiling. The DT checks use
`fdtget` and the host tests also need `dtc`.

```sh
BTIF_OUT=../out/btif BT_DTB=/path/to/merged.dtb bash cezanne/bt/build-btif.sh
(cd ../out/btif && sha256sum -c SHA256SUMS)
python3 -B cezanne/bt/test_btif.py
python3 -B cezanne/bt/check_btif.py boot.txt --snapshot snap.txt
```

`GKI` defaults to `$HOME/cannon/gki-6.18.39`. For another kernel, pass its
expected release to `check_btif.py --release`. Supply the full kernel log and
a same-boot text snapshot with `/proc/modules` entries for `i2c_clock`,
`j10_btif_clock` and `btif_drv` plus the following resolved links.

```text
/sys/bus/platform/devices/1100c000.btif/driver -> /sys/bus/platform/drivers/mtk_btif
/sys/bus/platform/drivers/mtk_btif/module -> /sys/module/btif_drv
```

## Test 080

ACK `6.18.39-android17-6-g17b650a4e41b-ab17093686-4k` registered the
transport after `i2c-clock` supplied APDMA 112 and `j10-btif-clock` provided
gate 29. The driver bound to `1100c000.btif`, mapped BTIF, TX and RX at
Linux IRQs 413, 414 and 415, allocated both DMA FIFOs and initialized RX
and TX. Linux IRQ numbers may change between boots. The old vendor
`bt_drv_6885` module failed its ABI check separately.

The independent rebuild passed 23 clock and 89 transport import CRCs
against both symbol tables. Compared with the tested modules, only the GNU
build IDs differed. The registration check leaves IRQ delivery, radio power,
firmware startup, Bluetooth discovery and pairing unverified.

## Test 081

The v4 build includes the clock and transport by default. Both modules
loaded at boot after i2c-clock. The same registration check passed with
IRQs 405, 406 and 407. The remaining radio dependencies are unchanged.
