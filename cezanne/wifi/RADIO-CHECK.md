# MT6885 CONSYS resource check

Build the temporary diagnostic module against the same CCCI sources and
`Module.symvers` used by the running J10 kernel. It requires the prepared
ACK tree used by [the wireless core](CORE.md).

```sh
export RADIO_CHECK_OUT=../out/radio-check
export MD_SYMVERS=../out/md075/drivers/misc/mediatek/Module.symvers
bash cezanne/wifi/build-radio-check.sh
(cd "$RADIO_CHECK_OUT" && sha256sum -c SHA256SUMS)
```

Copy the three output files to a separate directory on the target. After
Android and both CCCI modules have started, run `sh test-radio-check.sh`
from that directory in an authorized root shell. The script checks the
target release, module state and file hash. It loads only the diagnostic,
prints the result and unloads the diagnostic on exit.

The probe queries the regulator selectors, supported voltages and enable
states. It obtains and releases the clock without preparing it. It
compares the two CCCI tables, the address API used by ConnV2 and the DT
reservations. It never maps or reads shared payloads, toggles a supply,
changes protection settings or starts a radio.

| Missing bit | Failed check |
| --- | --- |
| 0–4 | VCN13, VCN18, VCN33_1_BT, VCN33_1_WIFI or VCN33_2_WIFI |
| 5–6 | CONN clock lookup or PMIC binding |
| 7–8 | CONSYS or WLAN no-map pool geometry |
| 9–10 | Cacheable or non-cacheable CCCI bank and LK reservation |
| 11–12 | MCIF or Wi-Fi proxy metadata, mapping flags and exported address |
| 13 | Overlap between any two of the four pools |
| 14 | MT6359P LDO configuration read via the PMIC wrapper |

## Test 086 preparation on 085

All 32 symbol versions matched both ACK symbol lists plus the md075
exports. The device returned `missing=0` and `mpu_bound=N`. All five
regulators were disabled and supported the stock targets. VCN13 and VCN18
were set to 1.3 V and 1.8 V. All three VCN33 selectors read 3.5 V while
disabled. The stock driver requests 3.3 V at startup. A disabled selector
value does not measure the voltage delivered under load.

The CONSYS and WLAN pools measured 0x450000 and 0xf20000 bytes. The
cacheable bank measured 0x4960000 bytes with the 0x180000-byte MCIF
window at MD address 0x48000000 left unmapped by CCCI. The
non-cacheable bank measured 0x1800000 bytes with the 0x8000-byte proxy
mapped at MD address 0x40100000. Both address exports matched the tables.

`mpu_bound` reports driver binding independently of `missing`. This check
does not verify the active EMI protection policy, power sequencing, RF
initialization or data transfer.

## Read-only vendor comparison

Run `sh test-radio-vendor.sh` on a booted stock or ACK J10. Save the output
on the host. The script uses Android shell utilities and reads seven public
firmware files, five init definitions, service properties, module paths
and device node presence. It leaves NVRAM, radio devices, service state
and properties untouched. Run it in the same privilege context on both
boots. Compare digests, the co-clock flag, HAL versions and the loader
readiness property. An inaccessible file also increments the missing count.
A zero count covers the expected vendor files, independent of device nodes
and module presence.

## PMIC configuration

The extended probe reads the MT6359P VCN18, VCN13, VCN33_1 and VCN33_2
configuration registers through the bound wrapper regmap. CON0 bit 1
selects software low power, CON1 bit 10 selects the SRCLKEN0 mode.
OP_EN and OP_CFG are the regular registers at offsets 6 and 12 from
CON0. The write-one aliases and interrupt status registers are excluded.

The J10 4.14 source selects bits 7 through 4 for the two common regulators
in RC mode, bits 6 and 5 for VCN33_1 and bit 6 for VCN33_2. OP_CFG is
clear for those users. Legacy mode uses bit 0 and sets OP_CFG for VCN18
and VCN13 only. This sample records initial state, with no assumption about
the active mode or the voltage delivered under load.

## Test 086a

All 36 symbol versions of the extended probe matched both ACK symbol
lists with the md075 exports. The probe returned `missing=0` and
`mpu_bound=N`. MCIF and the Wi-Fi proxy each returned `valid=1` and
`export_matches=1`. All four LDOs returned the same initial state.

| LDO | SW_LP | SRCLKEN0 mode | OP_EN | OP_CFG |
| --- | ---: | ---: | ---: | ---: |
| VCN18 | 0 | 1 | 0x8000 | 0x0 |
| VCN13 | 0 | 1 | 0x8000 | 0x0 |
| VCN33_1 | 0 | 1 | 0x8000 | 0x0 |
| VCN33_2 | 0 | 1 | 0x8000 | 0x0 |

Only bit 15 of OP_EN was set before radio initialization. No SRCLKEN
request from the stock radio sequence was active at this point.

The vendor check found all seven firmware files and five init definitions,
with `co_clock_flag=1`. The loader was running and
`vendor.connsys.driver.ready=no`. The BTIF transport was bound. The
vendor ConnV2, WLAN and Bluetooth upper drivers were absent, as were
`/dev/conninfra_dev`, `/dev/wmtWifi`, `/dev/stpbt` and `wlan0`. The
stock 4.14 node for the loader was `/dev/conninfra_dev` at 164:0. The
running Bluetooth service was `bluetooth-1-1`. The legacy Wi-Fi HAL
service `vendor.wifi_hal_legacy` was stopped. These observations do
not establish radio operation or validate the EMI policy.

## Same-device comparison after 086d

The seven firmware sizes and SHA-256 digests matched across 086a, 086d
and the 4.14 reboot. The 4.14 check ran as shell and the ACK checks ran
as root. All required vendor files were readable. Missing sysfs paths
alone cannot prove that a driver is absent, especially for built-ins.

| Observation | 4.14 | ACK 086d |
| --- | --- | --- |
| CONSYS ready / loader | yes / stopped | no / running |
| BTIF platform binding | present | present |
| /dev/conninfra_dev, /dev/wmtWifi, /dev/stpbt | present | absent |
| wlan0 and phy0 | present | absent |
| vendor.wifi_hal_legacy | running | stopped |
| bluetooth-1-1 | running | running |
| /sys/class/bluetooth/hci0 | absent | absent |

The 4.14 kernel bound mtk_btif and emimpu_drv. It exposed bt_drv under
/sys/module, even though bt_drv_6885 and the WLAN module names in the
vendor init scripts were absent there. Android reported Bluetooth on and
Wi-Fi associated. Check the MediaTek transport and Android state before
drawing conclusions from hci0 or a running HAL service alone.

The 4.14 log showed AP region initialization at 2.32 s. At 13.84 s the
loader reported CONSYS at 0xbcf00000 (size 0x450000) and MCIF at AP
address 0x88000000 (size 0x180000). The ConnInfra and Bluetooth init
calls returned zero. The MD-side MCIF address uses a different address
space. The ACK probe verifies pool geometry independently of the EMI
driver and cannot certify active protection or initialize ConnV2.
