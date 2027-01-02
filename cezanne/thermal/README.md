# Cezanne board and charger temperatures

Build using `J10_BOARD_TEMP=1 bash cezanne/build-v4.sh`. To rebuild just
the external module, run `BOARD_TEMP_OUT=../out/j10-temp bash cezanne/thermal/build.sh`.
The build checks the CRC of every imported symbol against the local build
and the prebuilt ACK GKI. The v4 packer loads j10-board-temp immediately
after j10-auxadc. The stock sensor hub is independent of these channels.

| Zone | Input | Conversion |
| --- | --- | --- |
| mtktsAP | AP AUXADC 0 | Board NTC, table 7 |
| mtktsbtsmdpa | AP AUXADC 1 | Board NTC, table 7 |
| mtktsbtsnrpa | AP AUXADC 2 | Board NTC, table 7 |
| conn_therm | MT6360 TS, channel 10 | 10 kΩ connector NTC |
| mtktscharger | MT6360 TEMP_JC, channel 8 | Charger junction |

The AP AUXADC provides calibrated millivolts. The 100 kΩ sensors use a
390 kΩ pull-up at 1800 mV. The 4.14 mtk_ts_bts.c table includes individual
degrees from 40 to 90 °C. The connector uses a separate 3.9 kΩ pull-up
and the curve from charger_cezanne/mtk_chg_type_det.c. Read raw TS codes
at 1250 microvolts per code. Channel 9 is the reference. Apply the 4.14
mt6360_pmu_adc.c junction offset after scaling, truncating to degrees.
With a code of 122 this gives 48 °C. The generic processed channel applies
the offset before scaling, which changes the result.

ADC errors propagate to the caller. Shorted, saturated or out-of-table
inputs return ERANGE. For the MT6360 the driver retries anomalous values
up to three times. A persistent valid high temperature stays visible.
No current limits, firmware, trips or cooling devices are programmed.
Leave AP AUXADC channel 4 unclaimed pending an identified consumer.

Run the host tests with both compilers. Omitting the DT argument runs
only the conversion tests.

```sh
CC=gcc bash cezanne/thermal/test.sh /path/to/merged.dtb
CC=clang bash cezanne/thermal/test.sh /path/to/merged.dtb
```

The tests cover 74 board and 34 connector reference points, all integer
AP input voltages up to 1500 mV, both 16-bit MT6360 input spaces, invalid
readings and the merged DT provider and channel references.

## Device measurements

On 086a a manual load created the three AP channels. Removing the module
restored the single battery zone. On 086c Android Thermal HAL 2.0 reported
SKIN and POWER_AMPLIFIER after boot. On 086d the three board sensors
sampled 50.0–50.2, 42.6–42.7 and 44.5–44.6 °C during startup. The connector
reported 38.1–38.2 °C with raw codes 886–887. The junction reported 48 °C
with code 122 and subsequently dropped to 43 °C. These are successive
samples. The running HAL exposed only SKIN and POWER_AMPLIFIER. The
kernel exposed all five plus battery. These readings establish neither
absolute calibration nor high-temperature shutdown behavior.

On the same phone running 4.14, the tzbts, tzbtspa and tzbtsnrpa
parameter files under /proc/driver/thermal reported 390000 ohms, 1800 mV,
4397119 ohms and table 7 on channels 0, 1 and 2 respectively. The three
board zones read 46.0, 42.5 and 43.6 °C in that order. The junction read
46 °C and conn_therm read 37.8 °C, consistent with the USB supply's
connector_temp value of 378. The two boots were sampled at different
times and loads.

## MT6885 LVTS handoff

The separate `j10-lvts.ko` observes already configured controllers. From
the modules checkout, use an isolated output directory and a merged DT.

```sh
export LVTS_OUT=../out/j10-069/all105/pm/lvts
bash cezanne/thermal/test-lvts.sh ../out/j10-069/pd096/pack/merged.dtb
bash cezanne/thermal/build-lvts.sh
```

Keep the module out of automatic loading. Its probe samples hardware and
requires a live, calibrated firmware handoff. It checks INFRA clock status
and validates the controller ID, selection, scale, periodic sampling,
pause bits, per-channel calibration and sample validity. These checks
cannot hold the bus clock active or prove that data is fresh. Confirm clock
ownership and firmware setup on hardware before relying on this path.

The maximum temperature in each complete group is exposed in millidegrees
Celsius under `/sys/class/thermal`. The names start with `j10-lvts-`.
The CPU group uses eight sensors across TC1 to TC3. TC4 to TC7 supply
APU, GPU, infra/camera and modem groups with two, two, two and three
sensors respectively. An incomplete group is skipped during probe and
a bad subsequent read returns an error. The module has no clock writes,
calibration writes, IRQs, thermal trips, cooling policy or HAL changes.

The host test takes the original conversion function and sensor layout
from the 4.14 MT6885 thermal driver. It checks all 254 accepted calibration
bytes against all 65536 raw codes, including sentinel and range handling.
It simulates all 127 controller masks and checks missing calibration,
gating and pause conditions. The live stock DT supplies a calibration
example only. The module always requires the actual boot tag.
