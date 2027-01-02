# J10 peripherals for ACK 6.18.39 r6

Use ./build.sh and ./test.sh from this directory. Build uses the matching
GKI tree at ~/cannon/gki-6.18.39 (GKI overrides it), the vendor PN553 ABI
header under ../../../stock, and the current ../led/i2c-clock.c. The clock
patch only applies to a build-directory copy. PERIPHERALS_OUT overrides
../../../out/j10-069/all105/peripherals. Each stripped KO is checked against
the source and prebuilt CRC tables and the KMI list, including the local
PWM symbols. BTF requires a vmlinux, which is absent on this host.

Run ./patch_dt.py base104.dtb new.dtb --ir --motor --nfc *before* the motor
patch. Options are independent. Use an unused output filename. Merge the
original DTBO afterward. The script also supports standalone merged trees.
The stock overlay sets channel 0, registers the NFC client and sets 400 kHz.
The NFC default state configures only GPIO17 CLKREQ. The script leaves the
vendor active state alone because it would assert VEN at probe.

- Replace i2c-clock.ko with ko/i2c-clock.ko. It includes I2C6 gate id 2,
  bit 1. Load the usual I2C controller, GPIO provider, then j10-nq-nci.ko.
  Check 6-0028 and /dev/nq-nci. IRQ 11, FIRM 10, VEN 18. Userspace controls
  power via PN544_SET_PWR (0/1/5/6). Basic NCI transfer and suspend IRQ wake
  are implemented. No P61 arbitration, secure element, firmware provisioning
  or PMIC DCXO trim. Verify NCI reset notification, tag reads and wake on a
  device before enabling the Android HAL.
- Load j10-pwm.ko before j10-irtx.ko and the DRV8846 consumer. The MT6885
  register map and gates follow stock drivers/misc/mediatek/pwm/mt6885 and
  clk-mt6885. PWM0 and PWM2 are mutually exclusive, with gate/source restore
  on exit. The motor caller must release after each finite burst via
  j10_pwm_burst(pwm, false, 0). /dev/irtx uses the packed 4.14 ABI with a
  trailing 32-bit duration, excluded from DMA. The driver derives a maximum
  one-second transmit time from bit count and carrier settings. Verify the
  physical carrier and output with a receiver before declaring IR working.
- Load j10-fsa4480.ko after I2C9 and Type-C core. Probe reads ID/status only.
  Read /sys/bus/i2c/devices/9-0042/switch_mode for the actual route. The
  optional --fsa adds endpoints and makes TCPM depend on the mux. Leave it
  off until the switch probes reliably. If enabled, load the mux before
  j10-tcpm.ko. The mux switches on TYPEC_MODE_AUDIO, checks the jack after
  200 ms and restores USB on detach. Stock sink-only TCPM does not supply
  passive audio detection. ACCDET and jack routing are still separate work.

Host tests use GCC/Clang with UBSan on the actual timing helper and check
48,120 carrier/duty combinations. They also check DT properties and graph
links before and after merging the original overlay. Pass the base DTB and
overlay as test.sh arguments to override defaults. No device test implied.
