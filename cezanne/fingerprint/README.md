# Cezanne GF3658 control driver

The 067 boot log contains 767 failed requests for the fingerprint 2.1
default interface. An earlier Android log (test044-first-android) also
shows the Goodix HAL retrying /dev/goodix_fp roughly every 200 ms with
ENOENT. These are different events. The number of failed interface
requests alone does not establish the power impact or the HAL root cause.

The 068p SPI1 and VFP drivers supply the bus and rail. A separate SPI
client must identify the chip and provide the Goodix control interface.
This implementation keeps all sensor matching in the existing vendor
trusted application. It does not provide raw transfers, input emulation,
authentication results, management of user data, or a userspace switch
for the selected application.

## Build and offline checks

From the modules directory with the prepared J10 068p and GKI outputs:

```sh
bash cezanne/fingerprint/build.sh
python3 -B cezanne/fingerprint/test.py
```

The build copies the local TEEI tree into ../out/fp068/isee and applies
the small provider patch there. It also checks source digests, symbol
versions and module dependencies. The host test checks 068p wiring,
original Goodix ioctl encodings, real transfer and control code using
a simulated SPI controller, and the existing TEEI and display exports.
It cannot exercise the phone's SPI bus, TEE, scheduling or Android HAL.

## Separate boot test

Keep the two modules under ../out/fp068/ko together in a separate candidate
ramdisk. Preserve the existing boot order of isee.ko and replace it only in
the candidate image. Do not hot-swap the running TEE provider. Place
j10-goodix.ko after mtk_disp_notify, mt6360-regulator and j10-spi1, before
Android starts vendor services. Omit the alternative j10-fp-check driver
that claims the same SPI client. No DT changes are needed beyond 068p.
Neither the normal packer nor the installed images are changed by the build.

The J10 driver verifies a 3.0 V supply and the G6 ID prefix 12 12 using
two 1 MHz transfers to address zero. It checks the IRQ, netlink channel
and display notifier. Only then does the provider select the original
Goodix application identifier and the driver publish /dev/goodix_fp.
The provider refuses to switch applications once another route has been
used. In that case probe fails with EBUSY. TEE loading and secure SPI
readiness are still checked by the existing provider.

INIT returns netlink protocol 29 per the original gf_spi_tee.c. The DT
property of 30 was read only for logging in 4.14. Notifications go only
to a socket registered by the process that opened the control node. The
firmware status flag follows the stock G6 policy of no REE update. Unsupported
commands return ENOTTY. The TEE provider retains its original exports and
adds a single selection function.

Hardware acceptance requires checking the probe result, node permissions,
HAL registration, real display and interrupt notifications, and retry
counts over comparable boot and idle windows. Confirm that touch,
keymaster, suspend and resume still work with the combined image.
## J10 v4 results

Build 069 read the G6 identifier over SPI1, registered IRQ 34 and
published /dev/goodix_fp. Android registered the HAL without a recorded
service death in the test window. Build 070 also initialized the driver
and opened the Goodix TEE application. Enrollment, finger matching,
display illumination and suspend behavior still need user tests.
