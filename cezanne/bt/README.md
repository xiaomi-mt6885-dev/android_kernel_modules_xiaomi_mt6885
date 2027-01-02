# Cezanne MT6885 Bluetooth

The bt104 vendor_boot image starts the MT6885 Bluetooth driver on J10 with
ACK `6.18.39-android17-6-g17b650a4e41b-ab17093686-4k`. The stock Android
Bluetooth HAL opens `/dev/stpbt`. The final CONSYS radio list contains only
`bt`. WLAN and joint calibration remain outside this test.

## Rebuild in a fresh directory

Run in the Cezanne modules checkout with the prepared ACK tree, the local
vendor symbol table in `../out/vendor` and the existing 096 and 102 inputs.
The script stages the local BTIF sources and the 6885 driver from
`$XAGA` (default `~/xaga/xaga-6.12-kernel`, tested at
`c56c40f5da138514b29eb07aef915aeff27a8594`). It applies `mt6885.patch`
and [the ConnFEM patch](fem/README.md) in the staging directory.

```sh
j=$(realpath ../out/j10-069)
g=$HOME/cannon/gki-6.18.39
w=$j/wifi102
o=$(mktemp -d "$j/bt-rebuild.XXXXXXXX")

GKI="$g" BT_OUT="$o" WIFI_OUT="$w" JOBS=6 \
    BT_DTB="$j/pd096/pack/merged.dtb" bash cezanne/bt/build.sh
(cd "$o" && sha256sum -c SHA256SUMS)
python3 -B cezanne/bt/test_btif.py
bash cezanne/bt/fem/test.sh "$o"

python3 -B cezanne/bt/pack_v4.py \
    --base "$j/pd096/offline-v4/vendor_boot.img" \
    --overlay "$j/pd096/pack/overlay.dtbo" \
    --shared "$w/ko" --ko "$o/ko" --fw "$j/bt103/fw" \
    --build "$g/out-vendor" --out "$o/offline-v4/vendor_boot.img"
```

The output path must be new. The packer checks the base, overlay, shared
modules and stock firmware against pinned SHA-256 digests. It reads back
the ramdisk, checks the load order and compares symbol CRCs against the
kernel and preceding modules. The bt104 additions matched 488 imports.
A repack using the original bt104 modules matched the flashed partition
byte for byte. Rebuilding in another directory changed GNU build IDs.
The stripped modules matched after excluding those notes.

## Boot path

* The 096 image supplies rfkill, the ACK `bluetooth.ko`, AP DMA clock 112,
  gate 29 and the [BTIF transport](BTIF.md). The packer retains these files.
* `j10-bt-fw.ko` retains references to four files from the vendor ramdisk
  before the root switch. The source files in `bt103/fw` came from J10
  `/vendor/firmware`. They are `conninfra.cfg`, `BT_FW.cfg`,
  `soc3_0_ram_mcu_1_1_hdr.bin` and `soc3_0_ram_bt_1_1_hdr.bin`.
* The shared 102 modules load in the order `emimpu`, `connfem`, `conninfra`.
  The MT6885 driver checks the 0x450000-byte CONSYS reservation and the BT
  radio registration before exposing the device. The MCU and BT firmware
  offsets are 0 and 0x100000. The MCU payload ends before the BTSYS crash
  log at 0x33000. The BT slot is 0x129400 bytes.
* The input 096 tree lacks a radio list. The packer sets
  `/consys@18000000/radio-support` in the base DT inside vendor_boot and
  verifies the merged tree with the 096 overlay. To check a saved final
  DTB, run `python3 -B cezanne/bt/check_dt.py --bt-only final.dtb`.
  The DTBO partition is unchanged.
* `bt_drv_6885.ko` loads last. The optional `--manual` mode used for bt103
  omits this module from the image and simulates its later insertion for
  the ABI check. The firmware log remains enabled. The optional coredump
  path is disabled because this ConnV2 tree retains callbacks across
  teardown. Dynamic low-battery TX adjustment requires `CONFIG_MTK_COMBO`.

## Phone checks on 2027-01-02

The original vendor module failed the ACK ABI check. Before bt103,
Bluetooth was off with seven recorded service crashes. With bt103, manual
insertion brought up HCI and all three off/on cycles passed. On bt104,
Android reached boot completion with SELinux enforcing and restored
Bluetooth automatically. The replacement loaded once at 5.86 s.
At 28.10 s, stock `init.bt_drv.rc` still tried its old vendor module and
logged an ABI rejection. The working driver remained loaded and owned
`/dev/stpbt` (major 192) and `/dev/fw_log_bt`.

| Check on bt104 | Observed result |
| --- | --- |
| Firmware and power | BT version 0x8a00, WMT power success and eight successful starts including boot |
| Seven off/on cycles | All 14 transitions completed on one boot, zero service crashes, two original bonds retained, BLE results after every enable |
| BTIF during cycles | TX DMA 198 → 1554, RX DMA 571 → 3842, wake IRQ 46 → 71 |
| Screen off for 33 s | Android entered Doze with AOD, Bluetooth stayed on and the stack paused scanning |
| Wake | Same Bluetooth PID and boot ID, eight BLE reports within six seconds, suspend success/failure stayed 0/0 |
| User-initiated pairing | Three bonds after pairing, BR/EDR and LE encryption success, Headset service connected. The LE link later disconnected while the classic connection remained up |

The connection check did not exercise A2DP playback, SCO call audio,
automatic reconnection, deep suspend or WLAN coexistence. The A2DP
snapshot had no active device. Scan result counts refer to reports and
can include repeat advertisements.

Evidence is in `../out/j10-069/bt104/device/` under `boot.log`,
`auto-snapshot.txt`, `auto-status.txt`, `cycles.txt`, `cycles.log`,
`cycle-{before,after}.txt`, `screen.*/screen.txt`, `phone-hci-events.txt`
and `phone-profiles.txt`. The two SHA-256 values below came from partition
readback. The boot hash stayed unchanged.

```text
24255d31c5635dfddfb8e82cdf60909985089da855453cae77da5d77e6cfe261  boot
5778f05cfceb67dbd89cbfd1ae6d248e0824c0d3979b4832aea7e88e5a5ddfb3  vendor_boot
```
