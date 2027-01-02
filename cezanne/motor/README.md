# Cezanne DRV8846 pop-up camera motor

Bench build only. Keep automatic loading disabled. Direction, endpoints,
Hall feedback and travel timing need physical calibration.

Run `bash cezanne/motor/build.sh` after building the J10 PWM provider.
`PWM_SYMBOLS` points to its Module.symvers. `MOTOR_DT` selects the input
DT and `MOTOR_OUT` the output directory. Offline copies check the PWM
route, default pin state and microstep selection. The script rejects a
forced-high STEP output. Host tests compare 32-bit and 64-bit ioctl layouts
with the stock header and exercise the duration limits.

The driver requires both an explicitly armed module and the prepared
xiaomi,cezanne-drv8846 binding. The stock pinctrl default would assert
power and sleep early. The bench copy keeps only the STEP mux in that state
and requests the other five GPIOs separately. The /dev/ti-drv8846 ABI
supports status, time, poll and bounded single or two-stage travel using
finite PWM bursts. The 4.14 debug timings are upper bounds only. They do
not establish safe travel on an individual mechanism.
