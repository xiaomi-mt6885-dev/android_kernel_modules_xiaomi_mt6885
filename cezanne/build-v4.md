# Cezanne J10 v4 build

From the modules checkout, run the following on a Linux filesystem.

```sh
OUT=../out/j10-071 bash cezanne/build-v4.sh
(cd ../out/j10-071 && sha256sum -c SHA256SUMS)
```

Use a fresh OUT path without spaces. The script rejects an existing directory.
Omit OUT to create a unique directory under ../out. Relative paths resolve
from the modules checkout. The final pair is in OUT/v4-current. OUT/v4-base
is an intermediate build. The script builds the vendor drivers and early
init, then adds SPI1, the matching Goodix and ISEE drivers, AKM09970, the
FAN53870 camera supplies, the SCPSYS CONN clock, [BTIF](bt/BTIF.md) and the
modules in modem.load. It leaves personal KernelSU files untouched and
excludes them from the build. It does not flash or test the phone.

## Local inputs

- GKI defaults to `$HOME/cannon/gki-6.18.39`. Supply the prepared
  `6.18.39-android17-6-g17b650a4e41b-ab17093686-4k` tree with common,
  out, out-vendor, dl/Image.gz, toolchain/clang-r596125 and the built
  modules/gki-ko/ack-helpers directory including Module.symvers. The
  kernel image and four ACK helper modules are reused from this tree.
- Keep the original Cezanne 4.14 sources in ../stock for the Goodix and
  AKM source checks. BACKUPS defaults to ../backups and needs the unpatched
  MIUI V14.0.5.0 SJNCNXM boot as official.img, the matching dtbo.img,
  fstab.emmc, fstab.mt6885, fstab.mt6889 and the J10 CS35L41, AW8697 and
  GT9896 firmware files listed in build-v4.sh.
- Install Bash, GNU make and coreutils, Python 3, rsync, patch, kmod,
  device-tree-compiler and aarch64-linux-gnu-gcc with static libc.

## Wireless clock

The J10 v4 build registers clock 1 at /scpsys@10001000 after the PMIC
regulators. Only a CONSYS consumer requests a power transition. On test079
the consumer lookup succeeded, the clock had zero enable and prepare counts,
and the domain remained off (CON=0x12). This test covers registration only.
The EMI MPU provider, radio firmware and vendor services are separate.

## Sensor hub

Set `J10_SENSOR_HUB=1` to include automatic SCP calibration and Nanohub
before the stock sensor HAL starts. This opt-in path needs the same
Cezanne 4.14 sources. See [sensor testing](sensors/README.md) for the
081 Android results and remaining suspend and calibration checks.

## Torch

Set `J10_TORCH=1` to include the [MT6360 torch driver](torch/README.md).

## Board and charger temperatures

Set `J10_BOARD_TEMP=1` to build the [five J10 temperature inputs](thermal/README.md).
This path uses the MT6360 ADC and the AP AUXADC from the modem build. It
adds two ADC consumers to the base DT in vendor_boot. The overlay and
the Android vendor partition stay unchanged. The driver only measures
temperatures. CPU and GPU protection and charger policy are separate.

## Saved GM30 cycles

Set `J10_GM30_RESTORE=1` or pass `--gm30-restore` to pack.py to expose
the J10 gauge's one-shot write-only input. The default is off. This
changes the base DT in vendor_boot and leaves the overlay alone. The
build does not install the [optional GM30 reader](charge/README.md#restoring-saved-gm30-cycles-on-618).
It runs separately as a KernelSU module after Android finishes booting.
Without a successful import, J10 returns ENODATA for cycle_count.

## GPS reserved memory

Set `J10_GPS_MEMORY=1` or pass `--gps-memory` to pack.py to connect
the MT6885 GPS node to the existing 1 MiB no-map reservation. The v010
module looks up `memory-region` on J10 when LK supplies no EMI address.
The base DT in vendor_boot gets a phandle and a reference. Allocation
stays dynamic. The stock overlay is unchanged. Run the offline checks
on either a regular or a GPS-enabled build with the following command.

```sh
python3 -B cezanne/gps/test-dt.py "$OUT/cezanne.dtb" "$OUT/overlay.dtbo"
```

The checks cover the merged tree, four register ranges, seven IRQs and
the L1/L5 pin states observed on J10. They do not establish runtime
allocation, memory protection, firmware startup or a location fix.
This option does not include or load a GPS or ConnInfra module.
