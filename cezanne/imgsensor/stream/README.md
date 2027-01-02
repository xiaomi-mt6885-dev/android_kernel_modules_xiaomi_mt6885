# Cezanne IMX682 Sunny V4L2 preview source

Bench build only. The 104 DT has no reciprocal endpoint graph and the
current SENINF diagnostics cannot receive pixels. Leave this module out
of automatic loading and keep the existing production camera bindings.

## Reproduce the offline checks

Run `bash cezanne/imgsensor/stream/build.sh` from the modules repository.
The script accepts `GKI`, `J10_STOCK`, `STREAM_DT` and `STREAM_OUT`.
The default output is `out/j10-069/all105/camera/stream` in the J10 tree.
The DT check verifies the board wiring shared with the single-shot ID
driver. It does not assert that a receiver exists.

The generator selects the 4.14 IMX682 Sunny C-PHY branch, checks the
timing registers and preserves all 639 global and 74 preview writes in
order. A mutated D-PHY selection must fail. The host tests run the
driver's sequencing code under GCC and Clang UBSan with a simulated
sensor. They cover 1,775 single-operation failures, invalid or short ID,
wrong clock, LRC present and absent, bad format readback, stuck frames
and standby timeout. The build compares every imported symbol CRC to
both the vendor and target GKI tables. These tests cannot validate
physical rail voltages, sensor response times, CSI signaling or DMA.

## Resource and data path

The platform match requires `xiaomi,j10-imx682-stream` on
`/kd_camera_hw1@1a004000`, stock GPIO and regulator wiring and exactly
one reciprocal connection to `/seninf_top@1a004000`. Both endpoints must
specify CSI-2 C-PHY and three distinct trios numbered 0 through 2.
Power-up also requires one enabled link to that SENINF V4L2 subdevice.
Probe reserves resources without running the sensor. Only the receiver
can start the stream. No userspace subdevice node is requested.

The driver borrows the running 24 MHz CAMTG1 clock, verifies the source
and pin state again when starting, and uses the J10 MAIN power sequence.
It reserves 7-bit address 0x1a on I2C2, checks ID 0x0682, confirms standby
and programs normal orientation and the preview tables. Valid EEPROM
tags 1 and 2 at 0x0de2 and 0x0de3 enable 504 bytes of LRC correction
from 0x0de8. Each half has 252 bytes, written to sensor registers from
0x7b00 and 0x7c00. An EEPROM transfer failure aborts configuration.

After reading back the CSI mode, RAW10 depth and 4624 x 3472 dimensions,
the source requests streaming at nominal 30 fps and waits for changes in
the sensor's frame counter. On stop it waits for standby, holds reset,
isolates MCLK and releases PDN and supplies in reverse order. It restores
the inherited pin only after checking the source. A shutdown error blocks
reuse. The I2C adapter is held only during sensor setup and teardown.

## Remaining integration

Do not combine this driver with another owner of MAIN GPIOs, rails,
CAMTG1 or I2C2 address 0x1a. A functioning receiver still needs PHY
configuration, powered SENINF and ISP clocks, M4U and LARB routing,
buffer queues, interrupts and verified frame delivery. Check actual
Bayer order, timing, exposure and gain with captured frames before
connecting an Android HAL. A sensor frame count alone cannot prove capture.
