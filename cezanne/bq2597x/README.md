# J10 charge pump monitor

From the module checkout, run `bash cezanne/bq2597x/build.sh` followed by
`bash cezanne/bq2597x/test.sh`. The defaults use the adjacent stock tree,
`../out/j10-069/all105/sco-lk/merged.dtb` and `../out/j10-069/all106/bq`.
Override them with `CEZ_STOCK`, `BQ_DTB` and `BQ_OUT`. The host tests compare
the staged driver against the 4.14 conversion routine under GCC and Clang
with UBSan. They do not validate the physical ADC or charging.

This diagnostic module is for an unbound J10 I2C9 client at 0x66.
It refuses a bound device, including one owned by the separate
`cezanne/charge/pump` power supply observer. It does not register a driver,
enable the pump, start conversions, change protection settings or read
latched interrupt flags. Module initialization only reads 13h, 0Ch, 0Dh
and 10h. No automatic installation or boot loading is required.

## Read-only files under /sys/module/j10_bq2597x/parameters

- `status` retains the previous model, presence, charge enable and fault
  fields. `alarms` decodes live battery OVP, OCP, UCP, bus OVP, OCP and
  conversion completion from 0Dh. Each file performs the same four reads.
- On BQ25968 (ID 0x16) only, root may request one conversion per read of
  `ibus_ma`, `vbus_mv`, `vac_mv`, `vout_mv`, `vbat_mv`, `ibat_ma`,
  `tsbus_raw`, `tsbat_raw` or `tdie_decic`. Current is signed mA, voltage
  is mV, die temperature is in tenths of a degree C and thermistor
  readings are raw signed codes. Each file samples independently.
- The ADC must already be running continuously with a completed sample
  and the requested channel enabled. Reads check the appropriate input,
  battery, thermal and 5 mOhm IBAT settings. The module rechecks identity,
  control, status, faults and configuration across the word read. A missing
  or unstable conversion returns ENODATA. Saturation endpoints, all ones,
  nonpositive voltages and die temperatures outside -40 to 150 degrees C
  are also rejected. A lost or changed device can return ENODEV.

Stock 4.14 enables the IBUS, VBUS, VAC, VBAT and IBAT scans at ADC init.
VOUT, TSBUS, TSBAT and TDIE are initially disabled by that code.
Historical J10 067 and 069 readings on a PC port were BQ25968 standalone,
adapter and battery present, charge_en=0, int_stat=0x06, fault_stat=0x00.
At that status ADC_DONE is clear and the ADC files return ENODATA.
