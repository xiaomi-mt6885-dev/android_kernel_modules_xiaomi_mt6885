# Cezanne FAN53870 camera supplies

## Reset wiring and board selection

The 4.14 J10 live DT maps the FAN53870 on I2C7 at address 0x35 to
GPIO134, phandle 0xb4. The Goodix reset is on GPIO20 and its IRQ is on
GPIO21. In the unmodified base the PMIC state is named
`/pinctrl/reset_active@gpio134`. The overlay creates a distinct
`/pinctrl/reset_active`. Some versions of libfdt match the latter to the
former during overlay application. The resulting merged state controls
GPIO20 and is unsafe to use as a PMIC reset.

Call `fan_dt.prepare_base(dt)` on the staged ACK base before applying the
original J10 overlay. It renames the GPIO134 state to
`/pinctrl/j10-fan53870-reset` and keeps the original phandle, output-high
and slew rate. Call `fan_dt.check(merged)` after the merge. This verifies
GPIO134, GPIO20, GPIO21, the I2C7 bus and all seven supply links.
The stock overlay is unchanged.

The original cam4_pnd0 and cam4_pnd1 pin states also refer to GPIO134.
J10 selects hi1337sunny_mipi_raw for cam4. Its sequence in the MT6885
`camera_hw/imgsensor_cfg_table.c` uses RST, AVDD, DVDD, DOVDD and MCLK.
It never selects PDN. Keep this pin reserved for the PMIC and recheck the
power sequence before adding any other camera module.

## Host verification

Run from the Cezanne modules repository. The staged base passed to the
standalone test must already have the ACK bus aliases, GPIO properties and
I2C timings, with the stock FAN pinctrl references intact.

```sh
bash cezanne/camera/build.sh
python3 -B cezanne/camera/test_dt.py "$STAGED_BASE" "$OVERLAY"
python3 -B cezanne/camera/fan_dt.py "$MERGED_DTB"
```

The build tests all 7 × 256 VSET codes, compiles a standalone 6.18.39
module under `$CAMERA_OUT` and validates its symbol CRCs. The default
output directory is `../out/audit068/fan53870/`. The standalone DT
test merges a temporary copy with the overlay and rejects malformed
reset states, bus properties and supply references.

## Power policy

The module checks both reset mappings before registering its I2C driver.
The FAN pinctrl state is named `active` so the driver can release
RESET_B under the I2C adapter lock. This keeps I2C7 idle at the rising
edge. A 100–200 µs settling delay is a local margin. The adapter lock
is released before regmap performs any I2C transactions.

The driver requires PID 0x01 and reports the board revision on success.
The chip has seven regulators and uses 8 mV voltage steps. See onsemi
FAN53870/D Rev. 11, Tables 6 and 7 and the RESET_B section on page 20.
Codes 1–98 on L1/L2 are reserved, so the minimum supported voltage is
800000 µV despite the lower bound in the stock DT. Readback code zero
reports the factory default. L3–L7 stop at 3396000 µV under the J10
3400000 µV ceiling.

| LDO | DT consumer | DT init request in µV | First enable fallback in µV |
| --- | --- | ---: | ---: |
| 1 | cam1_vcamd | 1150000 | 1152000 |
| 2 | cam4_vcamd | 1200000 | 1200000 |
| 3 | cam0_vcamd | 2800000 | 2804000 |
| 4 | cam4_vcama | 2800000 | 2804000 |
| 5 | cam0_vcama | 2800000 | 2804000 |
| 6 | vcamtaf | 2800000 | 2804000 |
| 7 | vcamwaf | 2800000 | 2804000 |

Probe reads the identification, enable and voltage registers and
registers the supplies. It leaves the selectors and enable bits alone.
The first explicit enable uses the DT fallback unless a consumer already
requested a different voltage. A request outside the available steps
fails. For example, exact 1.100 V fails because the next code is 1.104 V.
Consumers must provide verified voltage tolerances, check request errors
and handle any failed power-up sequence. The driver checks a programmed
selector before enabling and refuses live voltage changes.

## Board acceptance

Confirm the live GPIO mappings, pin ownership, PID, RID, seven registered
regulators and unchanged initial enable mask. Verify Goodix after boot
and across suspend and resume. Sensor IDs, rail tolerances, power
sequencing, autofocus and ISP streaming require separate device tests.

### J10 test 078

The 6.18.39 boot log reports PID 01, RID 01 and enable mask 00. The
live pinctrl owner of GPIO134 is 7-0035. All seven rails stayed disabled
in 13 snapshots during four display sleep and wake cycles. The Goodix
touch input remained registered and the fingerprint provider reported
zero HAL deaths. This run did not enter system suspend. Sensor power
and streaming still need their own tests.
