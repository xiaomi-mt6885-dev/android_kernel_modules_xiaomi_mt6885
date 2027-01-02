# Cezanne MT6359P and GM30 readout

From this directory, build against the prepared ACK tree in a fresh output directory.

    bash test.sh
    GKI="$HOME/cannon/gki-6.18.39" FGD_OUT=/tmp/j10-fgd bash build.sh

The build produces two ARM64 modules. The composite mt6359p-battery.ko
provides the gauge and the J10 read-only j10_gauge_read export. It publishes
the gauge only on Cezanne with both kernel-gauge and gm30-restore enabled.
Instantaneous current and average current use signed 0.1 mA values inside
the driver and microamps at the Android interface. The IAVG fallback reads
CURRENT_OUT within the same latch window. The common property cache only
records successful conversions and always fetches an uninitialized entry.

The separate j10-fgd.ko requires this gauge export. Keep it out of automatic
startup. Protocol 26 has one registered owner in init_net. Registration
checks sender identity and port ID. Socket release drops the owner.

The 19 reads use command numbers from the 4.14 battery_cezanne sources.

* Eight read battery presence, temperature, USB presence, current sign,
  charger state, average current, elapsed boot time and VBAT. Command 35
  matches fg_get_system_sec() in the 4.14 mtk_battery_core.c, which uses
  get_monotonic_boottime() in whole seconds.
* Eleven read CAR, battery removal state, shutdown and removal times, gauge
  reset status, ZCV, IAVG validity, RTC UI SOC, CON0 SOC, NVRAM failure and
  RTC-invalid state. Invalid RTC data cannot supply UI SOC.

The four customization functions use the stock production defaults.
Unknown commands return EOPNOTSUPP. Configuration tables, daemon event
IRQs and external SOC control remain incomplete. There is no daemon
takeover or RTC write in the transport. The cycle importer is independent.
