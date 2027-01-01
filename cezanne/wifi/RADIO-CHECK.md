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
