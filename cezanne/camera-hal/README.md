# Cezanne IMX682 HAL enumeration

This manual bring-up module implements the native AArch64 J10 descriptor
queries for MAIN only. It requires the same DT, FAN53870 driver, idle
hardware and clock configuration as the adjacent imgsensor ID test.
Load one of the two modules at a time. Both claim the same platform
device. Keep this diagnostic module out of automatic load lists.

## Inputs and build

Run the following commands in the modules checkout. The reference kernel
is the Cezanne GPL 4.14 tree at 40deaee23c02329842d7540dca83886ea1ef40a7.
GKI points to the ACK checkout with the vendor build and both symvers.

    export J10_STOCK="$PWD/../stock"
    export CAMERA_ENUM_OUT="$PWD/../out/j10-069/camera-hal079"
    bash cezanne/camera-hal/build.sh

The build stages the existing J10 ID probe without its module
registration. On a successful probe it preserves the ID read over I2C.
The new registration publishes kd_camera_hw only after the ID matches
and the original cleanup has completed. The read path uses immutable
descriptors and does not power the sensor again. Unbinding invalidates the
cached ID. The stock GPL sensor declarations, get_info and get_resolution
run on the host to generate the mode descriptors. No vendor DSO, EEPROM
data, register writes or proprietary ROM files enter the module.

The host unit test checks the shared dispatcher including rejection of a
missing or wrong hardware ID, bad lengths, null pointers, non-MAIN indices,
other ioctls and unavailable features. The static AArch64 j10-camera-check
binary uses only valid descriptor requests on the hardware. Set AARCH64_CC
to select a different AArch64 Linux cross-compiler.

## ABI observed on the phone

The active ROM on build 080 supplied /vendor/lib64/libcam.halsensor.so
with SHA-256 02e22c8870d0f585f9378c59cd7b73fc269c93a7e027ccfe23ee3c8acf947851.
ImgSensorDrv opens /dev/kd_camera_hw. The two native ioctls each have
a 24-byte outer request. There is no compat handler.

| Operation | Request | Payload |
| --- | --- | --- |
| SET_DRIVER | 0xc018690f, feature 3107 | 48 bytes, measured ID and 32-byte name, null callback |
| GETINFO2 | 0xc0186941 | 296 bytes of info and 108 bytes of resolutions |
| Period, pclk, MIPI rate, default fps | 3130, 3129, 3111, 3059 | Scalar in the second 64-bit slot |
| Crop | 3081 | 32 bytes through the second slot's userspace pointer |

The ROM iterates 20 possible scenario numbers. The board defines nine.
Unsupported slots, VC_INFO2 (absent from this GPL IMX682 sensor), OPEN,
streaming, arbitrary register access and unsupported features return an
error. The board's static capabilities do not imply working CSI, ISP,
autofocus, calibration, preview or image capture.

## Auto-exposure descriptor queries

The 4.14 sensor feature handlers and kd_imgsensor_define.h define these
additional queries. They have been tested on the host. The earlier build
080 measurements below predate them.

| Feature | 64-bit payload slots in order |
| --- | --- |
| 3133 GET_GAIN_RANGE_BY_SCENARIO | scenario, minimum gain, maximum gain |
| 3134 GET_BASE_GAIN_ISO_AND_STEP | minimum ISO, gain step, gain type |
| 3135 GET_MIN_SHUTTER_BY_SCENARIO | scenario, minimum shutter, exposure step when present |

MAIN returns gain 64 through 4096, ISO 50, step 1 and gain type 0.
Minimum shutter is 9 lines with an exposure step of 2. Each MAIN request
uses 24 bytes. The aux module shares this dispatcher and has per-sensor
descriptors. These commands report limits only. They do not read current
exposure or change sensor gain. The build checks the source assignment
slots and enum values before generating data.

## Device checks

After a manual load, verify the MAIN ID and cleanup messages, check the
rails again and run j10-camera-check as root. It requests the ID, both
info blocks, gain metadata and seven queries for each of the nine modes. Check the result
for 0682, imx682sunny_mipi_raw, 24 MHz, 4624 by 3472 preview and 9248 by
6944 custom4. The diagnostic node defaults to 0600. For a HAL trial
after boot, mirror the live phone's post-fs-data rules in
/vendor/etc/init/hw/init.mt6885.rc lines 618 and 642 on this node only.
They assign system:camera and mode 0660. The camerahalserver service
runs as cameraserver with the camera group. A kernel GETINFO2 log line
identifies the caller. Check service logs and CameraService separately.

The optional sensor-query.c probe calls the exported ImgSensorDrv
getInstance, init, searchSensor, getID, getName and uninit functions from
that phone's own library. It is tied to this C++ ABI. Build it separately
with an Android NDK AArch64 API 31 compiler.

    aarch64-linux-android31-clang -Wall -Werror -O2 \
        cezanne/camera-hal/sensor-query.c -ldl -o "$CAMERA_ENUM_OUT/j10-probe-hal"

Check the exit status and printed sensor name. A linker error means the
library could not run in the test process. No provider or streaming claim
follows from an isolated descriptor test.

## Observed on build 080

The manual test used j10-camera-enum.ko with SHA-256
75a12c3252d7095a40bbe46113e101df16d7cd90d5b8755aa9040edc13f7236e.
All 47 descriptor requests from j10-camera-check passed. The phone's
vendor searchSensor returned 0 with ID 0682 and imx682sunny_mipi_raw
and exited cleanly. The kernel logged GETINFO2 for j10-probe-hal.
The isolated vendor test used this process-local library path.

    LD_LIBRARY_PATH=/vendor/lib64:/vendor/lib64/hw ./j10-probe-hal

CameraService still listed zero cameras. The provider's HalSensorList
stopped at SeninfDrv initialization with ENOENT for /dev/seninf.
The test establishes MAIN descriptor compatibility only.
