# Cezanne AKM09970 Hall sensor

The stock MIUI motor service uses this sensor to track the pop-up camera.
The 4.14 kernel enables both CONFIG_XIAOMI_AKM09970 and
CONFIG_XIAOMI_MOTOR_DRV8846. The original J10 live device tree puts the
AKM on I2C9 at 0x0d with reset GPIO27, falling-edge IRQ GPIO0 and a
100 Hz default rate. The saved test044-first-android log shows the
motor daemon failing to open /dev/akm09970 and the separate motor
device. This module does not operate the DRV8846, move the camera, or
provide Android compass data.

## Build and offline checks

Run from the modules checkout with the adjacent stock and backups directories.

```sh
bash cezanne/akm/build.sh
python3 -B cezanne/akm/test.py ../out/v4-067/merged.dtb ../out/v4-068/merged.dtb ../out/v4-068p/merged.dtb
```

The build checks the original driver and UAPI header hashes, reuses the
stock ABI header directly, and checks imported symbol CRCs against the
prepared 6.18.39 GKI. Output is ../out/akm068/ko/j10-akm09970.ko.
Without arguments the test checks backups/live.dtb and out/merged.dtb.
It runs the driver's actual transfer, ioctl, IRQ, first-sample fallback,
power-management, close and disconnect functions against a fake bus
under UBSan. The mock does not model kernel locking or IRQ timing.

## Integration status

Load after i2c-mt65xx. No DT edits, new power rails, I2C bus scans, motor
commands, automatic module aliases or changes to vendor access rules.
The DT must describe I2C9 at 0x11cb1000 with the original GPIO properties.
The existing I2C clock and adapter drivers must already be active.

The driver requests the two named pins, resets the sensor, checks both WIA
bytes (48 c0), and holds reset low until activated. Only a successful probe
creates /dev/akm09970 and /sys/class/akm/akm09970/{chip_rev,debug}.
The driver preserves the four stock ioctls, 11-byte structure, poll events,
big-endian sample bytes, and debug interface. A short read or an ADC/XY
error cannot overwrite the last valid sample. Standby and last close drain
the threaded IRQ and delayed first-read work before asserting reset.

## J10 hardware checks

On 067 the 48 c0 sensor probed on 9-000d. On-device poll and ioctl tests
returned eight samples each at 20, 50 and 100 Hz. Standby stopped delivery
after each run and the IRQ count rose by 24. On the 069 v4 boot, ueventd
assigned system:camera 0660 and hall_device to /dev/akm09970. The vendor
motor service opened it. Run the standalone test only when the service
does not own the sensor.

```sh
aarch64-linux-gnu-gcc -static -Os -Wall -Werror -s -iquote ../stock/include/uapi/linux \
  cezanne/akm/smoke.c -o ../out/akm-smoke
```

Copy akm-smoke to a temporary executable directory on the test device
and run it there. The DRV8846 driver, calibration and camera travel
need separate validation.
