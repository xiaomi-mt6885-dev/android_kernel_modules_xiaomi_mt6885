# MT6885 J10 SENINF enumeration

This manual module implements the SENINF portion of the J10 arm64 HAL's
sensor discovery. Use it with the IMX682 hardware identification and
descriptor module in ../camera-hal. Keep both out of the boot load list.
The discovery interface does not support capture, CSI configuration or
preview. The test programs never start a stream.

## Build

From the modules checkout, run `bash cezanne/seninf/build.sh`. The default
output is `../out/j10-069/seninf086`. Set SENINF_OUT or GKI to override the
output directory or ACK checkout. Set ANDROID_SYSROOT to the Android NDK
LLVM sysroot to build the optional API 31 j10-sen-hal binary with clang
and lld. The static AArch64 j10-sen-check uses aarch64-linux-gnu-gcc.

The host tests exercise the shared CAM power logic, inject poll failures,
reject unknown clock and power states, and check window sizes, offsets
and clock requests. The module build checks each imported symbol in
both the vendor and ACK Module.symvers files.

## MUX handling

See README.md for the power and clock checks. This module only accepts
a fresh power-up matching the measured 0000ffff/0/0 MUX signature.
The active phone's J10 libcam.halsensor.so listed in ../camera-hal
dispatches SeninfDrvImp::disableCamMUX for indices 0 through 12 in
order during init (vtable offset 0xf8). The function clears one bit
of +0x410 on each call. The GPL seninf_dump_reg identifies +0x4a0
and +0x4a8 as MUX interrupt enable and status. Neither is written.

The module performs the same per-bit disable operation in the kernel
while the CAM domain is on. It checks readback on every step, including
bits 13 to 15 and the interrupt words. The final snapshot must read
0000e000/0/0 so that no route needs to change in the HAL. An unexpected
initial value, a failed readback or a power error rejects the open.
The host model checks 96 single-bit deviations from the reset values
and failure of each of the 13 writes.

The board kernel's mt6885/seninf/seninf_cfg.h declares a 0xa000 digital
window. The last two pages belong to cam_smi_subcom and cam_smi_subcom1
in the live DT. The module reports just 0x8000. It samples the three
MUX words at offsets 0x410, 0x4a0 and 0x4a8 while the camera bus is
ready and completes power-down before open returns. The 13 MUX enable
bits must all be clear. The digital mapping exposes only the first
read-only snapshot page. All other pages including the entire analog
window fault on access. No physical register range is mapped into user
space. This supports the observed SeninfDrvImp::init and uninit path
in the active J10 libcam.halsensor.so. Do not point a streaming HAL at
the diagnostic device.

The only supported CAM clock point is UNIVPLL / 4 at 624 MHz. The
driver checks the PLL and mux before reporting this value. MCLK requests
are restricted to an existing 24 MHz CAMTG1 handoff. Releasing the
reference leaves the original clock enabled. The other camera modules
require their own verified wiring, clocks and power controls.

## Search side effects

The stock HalSensorList search updates
`persist.vendor.camera.mi.module.info` and
`persist.vendor.camera.mi.module.infoext`. This happens in both search
and logical modes, even when a later check fails. The raw binary does
not restore them. Use check-hal.sh to save nonempty existing values and
restore them if the library wrote the measured MAIN-only inventory.
The script refuses a search with empty initial values. It returns 3
for that condition, an unexpected update or a failed restoration.
Record the original values externally
when testing across reboots. The script does not change service state
or node permissions.

## Manual checks

Use the matching ACK 6.18 J10 device, a quiet camera subsystem and no
running camera app. Check the seven FAN53870 supplies first. Never load
the test and enumeration module at the same time.

1. Load j10-sen-test.ko with stage=0, then remove j10_sen_test. This
   checks the resources and reads the handoff with no register writes.
2. Only after status=0 and restored=1, repeat with stage=1 for a CAM
   power cycle. Inspect the kernel messages and remove j10_sen_test.
3. If the original handoff returned, repeat with stage=2 for the
   three mux reads. Stop on any error, missing power acknowledgement,
   a MUX sample other than 0000ffff/0/0 or missing restoration. Remove j10_sen_test.
4. Load j10-sen-enum.ko manually. As root, run `sh check-hal.sh seninf`
   from a directory with j10-sen-check and j10-sen-hal.
   Expect init and uninit to return zero and CAM to be off after sampling.
5. Load ../camera-hal's j10-camera-enum.ko after checking that the
   IMX682 rails and pins are idle. Confirm the live ID and power cleanup.
   Put j10-camera-check in the same directory. Run `sh check-hal.sh search`.
   Check the sensor count, driver name and kernel GETINFO2 log.
6. `sh check-hal.sh logical` calls HalLogicalDeviceList::searchDevices,
   the first inventory query in the J10 2.6 provider's
   CameraDeviceManagerImpl::onEnumerateDevicesLocked. It reports devices,
   physical sensors, the first driver role, virtual ID and hidden flag.
   It does not start the provider or publish any camera. Stop before
   IMetadataProvider::create. The J10 libmtkcam_metastore.so updateData
   path can call OverriderDualCamCalData for both camera pairs. This can
   write calibration files under /data/vendor/camera and update
   persist.vendor.camera.mi.dualcal.state.
7. Remove j10_camera_enum, then j10_sen_enum. Recheck the power and
   pin state and both inventory properties.

A successful isolated HAL test verifies sensor discovery only. The
Android camera provider and image capture require separate verification.

## On-device results

With the manual j10-sen-enum.ko SHA256
a14450845943a9b4c5dde6f75c38b8b2cb2df273d94c4e9113bc09e80c9bc94b
on the J10 running ACK 6.18.39, the static check read
0000e000/00000000/00000000, CAM 624 MHz and TG1 24 MHz. The stock
SeninfDrv init and uninit calls both returned 0. The kernel logged
CAM off after both the static check and the separate library probe.

With the companion j10-camera-enum driver the hardware ID read 0682
and the driver restored its clock and supplies. All 47 descriptor
queries passed. The search probe verified the entire 32-byte raw
driver field for imx682sunny_mipi_raw separately from Xiaomi's role
SENSOR_DRVNAME_XIAOMI_back_main. HalSensorList::searchSensors and
queryNumberOfSensors both returned 1. The kernel logged GETINFO2
for the probe and a successful CAM shutdown. Attempts to discover the
other camera modules still generate unsupported clock and sensor
requests. CameraService listed zero devices after this isolated test.

The 086a boot repeated stages 0, 1 and 2 with status 0 and restored 1.
After those tests, the same phone returned the MAIN sensor ID 0682
and completed both searches. The stock HalLogicalDeviceList returned
searchDevices=1, devices=1 and sensors=1 with the back_main role,
virtual ID 0 and hidden=0. The kernel recorded GETINFO2 and CAM off
for both probes. This is an isolated device map within the test
process. The CameraService count of zero was measured before this run.

The stock libraries used for the logical probe were read from the device.
The 2.6 implementation was inspected to identify the inventory calls.
Only the sensor and logical libraries are opened directly by the probe.

| Library | SHA256 |
| --- | --- |
| libmtkcam.logicalmodule.so | d1844cc316fe38411d4b878e5c3c40fa15671d1c80590fbd6b86dd2cb32ea8dc |
| android.hardware.camera.provider@2.6-impl-mediatek.so | 9179118aaf3d6846f7cd7e7e4e63daf410fb690b005bd0b0b96fa1c949e974d8 |
| libmtkcam_metastore.so | a6a0713b5bfac8a4198779f1c56e5796ba361395798ef5e80ab948585fd9d893 |
