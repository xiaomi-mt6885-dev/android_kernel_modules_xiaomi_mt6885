# J10 MT6360 torch

Build with `J10_TORCH=1 bash cezanne/build-v4.sh` or put the module
from `bash cezanne/torch/build.sh` in the packer's ko directory and
enable `--torch`. The module loads after mt6360-core and uses the
existing MFD device and platform node.

The torch provides the original torch-light0 and torch-light1 LED paths
and a flashlight-only subset of the MediaTek /dev/flashlight ABI. One
emitter can run at a time. LED brightness 0 is off, 1 through 3 select
50, 75 and 100 mA, and higher values saturate at 100 mA. The ioctl
interface has four duties starting at 25 mA. The default ioctl timeout
is 600 ms and zero means continuous. Closing the controlling file,
suspending or shutting down requests off. The driver monitors faults
and retries a failed disable. Persistent I2C failure can prevent
confirmation of shutdown. Camera flash and strobe are unsupported.

Run from the modules tree.

```sh
bash cezanne/torch/test.sh
CC=clang bash cezanne/torch/test.sh
aarch64-linux-gnu-gcc -O2 -Wall -Werror -static \
    -Ikernel_device_modules-6.12/drivers/misc/mediatek/flashlight \
    cezanne/torch/smoke.c -o /tmp/torch-smoke
```

The host tests use a fake regmap. On an idle J10, torch-smoke queries
the ABI without enabling either LED. An explicit --pulse briefly enables
each channel at 25 mA and checks manual off, a 300 ms timeout and file
release. Keep the LEDs away from eyes. Read the MFD child's torch_status
attribute to verify FLED_EN, current selectors and faults.

Build 090 booted on J10 with SELinux Enforcing. Vendor init assigned
system:camera 0660 to /dev/flashlight and system:system 0664 to both
brightness nodes. For both ioctl and LED tests the enable register
read 0x0a or 0x09 while active and zero after off. The fault count
stayed zero. This checks the controller, without an optical measurement.
CameraService enumerated zero cameras, so Quick Settings remains unverified.
