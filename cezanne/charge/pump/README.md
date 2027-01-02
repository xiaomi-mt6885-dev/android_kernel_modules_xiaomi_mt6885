# J10 standalone BQ25968 power supply

This optional I²C driver binds the existing Cezanne DT client on bus 9,
address 0x66. It requires the 5 mΩ board description, standalone role
and device ID 0x16. It declines a conflicting supply name and relies on
I²C core binding to exclude other owners. Use this module separately from
the older `j10-bq2597x` monitor, which requires an unbound client.

From the modules checkout, use a merged device tree containing the board
overlay. The unmerged base has no charge pump.

```sh
export PUMP_OUT=../out/j10-069/all105/pump
bash cezanne/charge/pump/build.sh
CC=gcc bash cezanne/charge/pump/test.sh ../out/j10-069/all105/read104.dtb
CC=clang bash cezanne/charge/pump/test.sh ../out/j10-069/all105/read104.dtb
```

Keep `j10-bq25968.ko` out of automatic loading until device validation.
Binding can apply the board's original default pinctrl for the GPIO3
interrupt line. The driver makes no I²C register writes and requests no
IRQ, reset, conversion, protection setting or power contract. It exposes
the stock supply name with the generic Unknown type and leaves online
and charging status to the main charger. It has no setting callbacks.

After manual loading, verify `/sys/class/power_supply/bq2597x-standalone`
and the driver symlink for `9-0066`. Successful insertion alone cannot
confirm that I²C probe succeeded.

| File | Meaning |
|---|---|
| `model_name` | BQ25968 |
| `present` | Live adapter insertion bit |
| `health` | Current fault register, with voltage and current faults taking precedence |
| `live_status` | Admin-only identity, enable bit, adapter, battery, alarm and fault fields |
| `voltage_now`, `current_now` | Input bus voltage in µV and current in µA |
| `battery_voltage_uv`, `battery_current_ua` | Admin-only battery-side readings |
| `die_temp_decic` | Admin-only chip temperature in tenths of a degree Celsius |

Only status bytes 0x13, 0x0c, 0x0d, 0x10 and configuration bytes 0x14,
0x15, 0x2b are read individually. Conversion data uses a single word
transaction per channel. Registers 0x0a, 0x0e and 0x11 can clear flags
and are excluded. The ADC must already be enabled, continuously scanning
the requested channel and reporting completion. A missing input, disabled
channel, changing status, invalid reading or mismatched IBAT sense setting
returns ENODATA. No stale value is cached. The die channel also requires
thermal monitoring enabled. A charge-enable bit cannot prove converter
switching or current flow. The main charger retains all charging decisions.

The original 067 / 069 idle observation had interrupt status 0x06 and no
completed conversion. That case intentionally has no ADC result here.
The host tests replay this status, validate the register access list and
all transfer failures, check suspend handling and compare all five channels
across 65536 word values each with the original BQ25968 conversion path.
Device binding, ADC freshness and measured accuracy require separate
hardware checks. This module cannot validate or enable fast charging.
