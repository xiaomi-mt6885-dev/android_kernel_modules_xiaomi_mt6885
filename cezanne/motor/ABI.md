# DRV8846 offline ABI checks

Run `bash cezanne/motor/build.sh` from the module checkout. The default
output is `../out/j10-069/all106/periph-next`. The build reads the existing
J10 PWM provider's symbol table from `all105/peripherals/build` and prepares
test-only copies of the pd096 DT. No device or motor is used.

The stock 4.14 driver defines four commands. The J10 driver supports each
one with a 40-byte native or 28-byte compat payload. A SET request must
supply the entire payload before reaching the motion path. Only the first
five fields specify a motion. The remaining time and state are outputs.

The 4.14 paths `/sys/class/drv8846/ti-drv8846/debug` and
`/sys/class/drv8846/ti-drv8846/tuning` report the last accepted motion
parameters using the original strings. Both files are read-only. The
diagnostic class has no device number. The existing misc device retains
the single character node. The original sysfs write callbacks could
initiate motion and are deliberately omitted.

GCC and Clang tests compare the original 4.14 show routines with the port
and exercise its actual ioctl and poll code using mocked user copies,
locks, time and motion. The travel tests also enumerate the timing bounds.
These checks do not exercise kernel scheduling, physical travel, Hall
feedback, camera service ownership or power sequencing. The motor driver
remains a bench-only module with no auto-load alias, no default arming
and no new controller commands. The AKM09970 Hall device remains separate.
