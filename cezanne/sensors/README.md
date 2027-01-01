# Cezanne MT6885 sensor dependencies

Run from the modules repository with the original Cezanne 4.14 checkout in
`../stock` and a prepared 6.18 ARM64 4K GKI tree in `$GKI`. Use
`EXTRA_SYMVERS` to check a second prebuilt. The build only stages files
under `$SENSORS_OUT` (default `../out/j10-069/sensors076`).

```sh
EXTRA_SYMVERS=$PWD/../out/j10-069/prebuilt-check/ci-vmlinux.symvers \
    bash cezanne/sensors/build.sh
out=${SENSORS_OUT:-../out/j10-069/sensors076}
python3 cezanne/sensors/check.py ../out/j10-069/combo078/merged.dtb
cp ../out/j10-069/combo078/merged.dtb "$out/power078.dtb"
python3 cezanne/sensors/dt.py "$out/power078.dtb"
python3 cezanne/sensors/check.py --require-supply "$out/power078.dtb"
```

## What is staged

* `hf_manager.ko` uses the stock 2.0 manager and sensor IDs. In
  `hf_sensor_io.h` the stock status and sensor information requests both
  use a 68-byte packet. The 6.12 version uses 8 and 44 bytes respectively,
  so its ioctl numbers differ. The patch keeps the original headers,
  adapts timer, proc, class and scheduling calls, starts the worker before
  device publication, cleans up module resources, and rolls back partial
  sensor registration. An empty device list or an unready device reports
  READY as false.
* `j10-scp-memory.ko` supplies the three stock memory getters. A module
  cannot use the early `RESERVEDMEM_OF_DECLARE` hook from
  `scp/v02/scp_helper.c`. The J10 DT uses dynamic allocation, so the
  module looks up the allocated region with `of_reserved_mem_lookup`,
  checks the J10 range, then maps the 3 MiB no-map reservation WC. No
  memory contents or registers are changed. The original MT6885 table
  and the two J10 VOW options put the 1 MiB sensor FIFO at offset
  `0x4a700`. The physical base can change between boots.
* `j10-scp-hub.ko` is a client of the shared-memory provider and the
  SCP core. It does not probe hardware by itself. `pins.py`
  reads stock `scp_ipi_table.h` in TX-then-RX order and rounds each
  channel to an 8-byte boundary as in `scp_wrapper_ipi.c`. READY uses
  mbox1 bit 20 or mbox3 bit 15. The two pools use mbox2 and mbox4 bit
  17, reading 120 bytes starting at byte 136. AP sends 136 bytes on
  mbox2 bit 0. IPI headers carry a 32-bit ID and a 32-bit length.
  Unused TX bytes are zeroed. RX consumes and clears only its own bit.
  It validates IDs and lengths before dispatch.
* `j10-scp-core.ko` exports a single-session cold-start interface for
  an owning platform driver. It has no probe, binding, module parameter
  or userspace start switch. Loading the module never releases reset.
  The 26 MHz DVFS resource request and the core reset write are distinct.
  TOP selector 3 must already select clk26m. The driver only toggles its
  active-low gate if it was off, using the stock SET/CLR registers, and
  restores the original gate state on teardown.
* `j10-nanohub.ko` connects the SCP client to the J10 manager. A platform
  owner calls `j10_nanohub_start` and `j10_nanohub_stop` instead of the
  lower-level core entry points. Supply PMIC, trim inputs, a fault
  callback and private context. The bridge installs push and CHRE handlers.
  There is no automatic probe or startup switch.
* `j10-scp-platform.ko` is a standalone read-only driver for
  `/scp@10700000`. It checks runtime reserved memory, IRQ and MMIO
  descriptions, the reference clock and the APMIXED window. Its hardware
  reads cover TOP selector and meter status, GPIO195 and three PMIC
  registers. It never clocks or reads SCP, requests IRQs or invokes SMC.
* `j10-scp-power-test.ko` is an alternate, **hardware-changing** build
  of the same probe. It briefly activates and restores the dedicated
  SSHUB request under the conditions below. Neither probe starts SCP.
  They bind the same node, so use only one at a time. Both require
  explicit loading and have no dependency on the other modules.
* `j10-scp-owner.ko` binds the same node and starts the SCP after
  two successful cold checks and oscillator calibrations. It keeps
  the system awake during startup and releases its wake source when
  startup finishes. Loading this module changes hardware.

## Platform probe and transient supply test

Read the bound platform device's `preflight` attribute after a probe.
Its contents are a snapshot. Each named check returns zero on success
or a negative errno. The raw fields include `cfg0`, `ctrl`, `vreq`,
`buck`, `sram` and `mode`. The 077 read-only test reported
`vreq=1 pmic=-112 buck=0 sram=0 mode=0` with all other checks passing.
Here `-EHOSTDOWN` records a disabled SSHUB request after a successful read.

`dt.py` edits a DTB in place. Apply it during image assembly and check
the final merged tree with `--require-supply`. It connects SCP's
`vcore-sshub-supply` to a dedicated `buck-vcore-sshub` child of the
MT6359P regulator controller. The provider calls this rail `vcore_sshub`
and implements VSEL and EN in register 0x15aa. Stock 4.14 calls the same
request VGPU11_SSHUB. Neither boot-on nor always-on is requested.
The DTB copy in the example is for offline checks only.

The transient test runs only when all passive checks except PMIC pass
and the PMIC state check returns `-EHOSTDOWN`. It checks the DT, takes
exclusive ownership of an idle regulator, verifies the MT6359P revision
and the 400000 uV plus 6250 uV per step mapping, and requires inactive
VSRAM_OTHERS SSHUB and PMRC requests. It saves the old selector and
SRCLKEN11 bits. It requests 575 mV, waits at least 220 us, reads back
the voltage, programs the OP_MODE, OP_EN and OP_CFG bits to 0, 1 and 1,
enables SSHUB and reads back the PMIC. These settings follow stock
`scp/mt6885/scp_dvfs.c` with `SCP_VOW_LOW_POWER_MODE` enabled and
`pmic/mt6359p/v1/{pmic,pmic_lp_api,regulator_codegen}.c`.

Look for the kernel log containing `SSHUB verify=0` and `restore=0`.
The expected masked buck value is `buck & 0x7f1 == 0x1c1`.
A successful sysfs snapshot records the active test state even though
the request has already been disabled and restored. Confirm with a
fresh read-only probe. A nonzero restore error requires investigation
before proceeding. The rollback leaves voltage and mode unchanged if
it cannot establish that the request is off.

The 079 merged tree contains the dedicated request. Its hardware test
reported chip 0x5930, old selector 400000 uV, and initial OP_MODE, OP_EN
and OP_CFG values of 0x7fff, 0x8000 and 0. The test obtained
`verify=0 buck=0x1c1 sram=0 mode=0 restore=0`.

## Enabling automatic startup

Build with `J10_SENSOR_HUB=1 bash cezanne/build-v4.sh` from the modules
checkout. This adds the six modules below to the early load list via
`--sensor-hub --scp-supply`. The J10 vendor init.sensor_2_0.rc sets
system:system 0660 on /dev/hf_manager at post-fs-data. No additional
Android init script is required. The option defaults to off while
system sleep and calibration remain under test.

The owner takes the GPU device lock to serialize against the boot-only
cez-mfg TOP writer, requests the meter registers exclusively, and
reserves ULPOSC2 for the owner's lifetime. Recheck any new TOP writers.
A managed device link orders the owner before PMIC removal.

## Dependencies and first run

The automatic owner targets the same J10 board, 4K GKI and SCP bootloader
as the manual test. A fresh cold boot must have supplied the 4 MiB
firmware mblock, the 3 MiB SCP share and the dedicated MT6359P SSHUB
supply. Load the following six modules in order from a single build
after the GPU and PMIC drivers. Omit the separate platform and transient
rail test modules. Keep the manual and automatic modules separate.

1. hf_manager.ko
2. j10-scp-memory.ko
3. j10-scp-hub.ko
4. j10-scp-core.ko
5. j10-nanohub.ko
6. j10-scp-owner.ko

Loading the owner is the explicit startup trigger. It takes no parameters.
The optional v4 boot list uses this order. The owner uses a normal platform probe, so deferred binding
can complete after initial registration. Require the kernel message
`SCP auto ready` before evaluating success. Check for supply and clock
failures even when insmod succeeded. Never retry a released loader by
unloading and reloading the core. Recover with a fresh boot instead.

## Power and synchronization

The owner holds its wake source only across the automatic calibration
and startup sequence. The initial calibration must succeed and restore
SSHUB before a second calibration and cold start. There is no 120 second
timeout. Fault teardown runs once on the freezable system workqueue.

Suspend serializes full CHRE transactions and raw sensor requests,
pauses time synchronization and stops processing queued FIFO work.
A full frozen reader is bounded during suspend. A failed drain tears
down the session. The core closes the awake gate, drains transmitters,
masks and synchronizes the four mailbox IRQs and checks the calibrated
clock. It releases its 26 MHz SMC vote only after successful quiescence.
A rejected suspend restores the previous active state.

SSHUB, the prepared reference parent, the shared memory mapping and
firmware stay owned across sleep. Resume reacquires the SMC vote, checks
both reset aliases and the published DRAM reservation, then enables
mailbox IRQs. It resets the timestamp filter and synchronizes AP time
before re-enabling controls, replaying pending FIFO notifications and
restarting periodic synchronization. A failed resume is a fault. There
is no warm reload or automatic fallback to another firmware. The current
prototype retains the 26 MHz vote while the AP is awake. A failed
reacquisition during teardown falls back to the prepared CCF parent.
This rare hardware error path and firmware retention need board testing.

## Core and consumer contract

1. A caller bound to the SCP platform device must hold the MT6359 PMIC,
   keep the AP awake during startup and serialize probe and remove. Supply this unit's
   three measured ULPOSC2 trims for 196, 280 and 360 MHz or set all
   three to zero and provide both `claim_meter` and `release_meter`.
   With `prepare_sshub` the measurement callbacks are mandatory.
   A successful claim must serialize TOP ABIST and ULPOSC2 against every
   other user. The owner must ensure no other driver controls TOP_MUX_SCP
   or the SCP itself.
   Call `j10_scp_core_start` from sleepable context. The client and its
   private data must survive startup, interrupts and teardown. All
   callbacks must copy payloads or queue work without blocking or
   calling back into the driver. A fault must schedule stop asynchronously.
2. Preflight requires two distinct runtime no-map reservations. The
   3 MiB share is present in the base DT. LK adds a separate 4 MiB
   `mblock-<number>-SCP-reserved` for firmware. Its address is dynamic.
   MMIO and four disabled high-level IRQs are acquired before power-on.
   The core checks the VREQ GPIO and expects an existing 575 mV
   VGPU11 SSHUB request with stock modes by default. An owner that
   sets `prepare_sshub` instead acquires and holds the dedicated
   supply as described above. Teardown restores the original state.
   The SCP registers and SRAM are accessed only after clock, gate and
   DVFS resource acquisition. The loader and firmware ranges in TCM
   must lie inside the LK mblock. Both reset aliases read 0xff00 on
   both cores on a cold J10. After release both read 0xff01. Before
   measurement, check the cold aliases twice at least 1 ms apart,
   along with zero status, PC, watchdog, reboot, shared DRAM and mailbox
   registers, CLK_SW_SEL and CLK_ON_CTRL at 0x100, and zero CLK_ENABLE
   and CLK_HIGH_CORE. Repeat the checks after restoring the meter.
   A running core or stale mailbox prevents reset release. If measurement was requested, a successful
   claim allows calibration in cold reset using stock MT6885 ABIST ID 36.
   Calibration rejects busy clocks, stale counts, zero trims and errors
   outside 5 percent. It saves and restores TOP and oscillator settings
   and releases the claim before attaching the hub.
3. With the loader in cold reset, the core attaches the hub, publishes
   the shared region, enables the IRQs, then releases core 0. The stock
   loader starts core 1. IRQs handle READY, the two signal pools,
   C_SLEEP acknowledgments and logger announcements. The v02 logger
   announces itself on mbox3 bit 12. Acknowledge only INIT and WAKEUP.
   DRAM logging stays disabled and no TCM offsets from the logger are
   used. The SPM hook runs after reading a payload,
   before acknowledging consumed mailbox bits. Unknown pins are left
   uncleared and cause that IRQ to be masked and the client notified.
4. A valid 0x180000-byte system READY starts the three trim transfers
   over mbox1, TX bit 2 and ACK bit 26. No sensor transfer is allowed
   during calibration. The core checks CLK_SW_SEL for a ULPOSC switch
   and waits for SCP_INIT_DONE, which can precede or follow system READY.
   The hub publishes the FIFO and awaits SET_CONFIG only after both
   readiness notifications and calibration. A failed request cannot
   be retried after reset release without a fresh boot and loader.
5. The push worker must drain `j10_scp_hub_read` in notification order
   using the exact notified write position. Each call copies at most
   16 complete events. Validate sensor IDs before manager dispatch.
   `mtk_nanohub_ipi_sync` accepts 48-byte sensor requests with a matching
   response. CHRE messages and CHREX consumption tokens have separate
   APIs. An unanswered request blocks subsequent transfers after 500 ms.
   This protocol lacks a sequence ID to disambiguate late responses.
6. On removal, stop accepting work, call `j10_scp_core_stop` with the
   same platform device and drain the client's queued work before
   releasing its data or PMIC. The core disables and synchronizes IRQs,
   aborts pending waits and drains active TX, waits up to one second for
   both cores to halt, then asserts both resets even on timeout as in
   the stock recovery path. It releases the 26 MHz request, gate and
   clock, then frees its devres group. Do not reload to attempt a
   warm restart. The loader is consumed once and is never recopied.

## Nanohub reporting and control

* After SET_CONFIG, request the nine physical handles in stock
  `sensor_list.c` through GET_SENSOR_INFO. Only positive, named responses
  are published. A negative firmware response skips that handle. An
  invalid reply or empty list aborts startup. The bridge retains the
  J10 gains and magnetometer library name and uses one-based HAL types
  and zero-based SCP IDs.
* Once all six physical channels seen on J10 are present, register the
  34 firmware algorithms from stock mtk_nanohub_init_sensor_info. These
  include the factory streams and vendor triggers. Keep on-change and
  one-shot rates across batch requests. The firmware supplies the data.
  HF receives three components for gravity and linear acceleration, four
  for attitude and rotation, and one for steps and gesture states. Raw
  mode, factory configuration, calibration and self-test remain limited
  to physical channels.
* Synchronize AP boottime and CNTVCT on registration and every 10 seconds.
  Require the board's 13 MHz timer. Capture each write pointer, SCP time
  and counter pair in the IRQ. A worker compensates for transport delay
  and applies the stock 16-point filter, then drains 44-byte samples to
  76-byte manager events. The manager handles per-client enable and
  flush accounting. Stale samples, invalid IDs and unknown actions never
  reach the manager. A full client buffer is retried until delivery or
  stop. A full 64-entry notification queue schedules fault handling
  instead of losing the ordering of FIFO offsets.
* Enable, batch, disable, flush, calibration, self-test and configuration
  use packed CHRE WRITE frames with the stock word-wise CRC, sequence,
  optional ACK and one-byte WRITE response. The stock get_reply in
  nanohub/comms.c reads a second frame only when it received an explicit
  ACK. Handle both orders with length, sequence and CRC validation.
  Each received frame releases a CHREX token.
  The bridge commits a state change only on firmware acceptance. Raw
  mode and timestamp commands use the 48-byte sensor channel.
* The J10 manager command exposes eight configuration words. The stock
  gyro and magnetometer calibration arrays expect twelve and nine words
  respectively. Their configuration calls return `-EMSGSIZE` until a
  compatible source of all required information is available. This does
  not affect normal enable, sample or bias reporting.
* A fatal transport error notifies the owner once. Its callback must
  schedule teardown outside the IRQ, manager callback or report worker.
  Stop suppresses new work, wakes a blocked CHRE wait and cancels time
  sync and reporting before destroying the manager and stopping the SCP.

## Event probe

Compile the optional static ARM64 executable against the staged stock
headers after running the module build.

```sh
aarch64-linux-gnu-gcc -std=gnu11 -Wall -Wextra -Werror -O2 -static -s -I "$out/build" cezanne/sensors/hf-probe.c -o "$out/hf-probe"
```

During an active session, run `hf-probe` to list registered sensors
through `/dev/hf_manager`. Run `hf-probe accel`, `hf-probe gyro` or
`hf-probe mag` to request the respective vector sensor at 20 ms.
The vector tests poll for up to 3 seconds, require at least 16 data samples
with increasing timestamps and at least one change in the three axes,
and wait for a flush event. The other options are `light`, `luxb` and
`prox`. These request a 100 ms period or on-change reports for proximity.
They require a data event and a flush event within the polling window.
The probe sends FLUSH after the sample target or after two seconds,
whichever comes first. It reports the reply separately on timeout.
The probe issues a disable command on all paths
after a successful enable. A stationary sensor may fail the variation
check. These tests exercise the kernel API. They do not establish HAL
enumeration, calibration quality or physical accuracy.

## Validation boundary

The seven host programs execute staged code with ASan and UBSan.
They cover packet layouts, IDs, registration rollback, readiness,
64 allocation bases, five shared regions, and an untouched initial
reservation. Simulated MMIO and IRQs exercise the core and hub together,
including both READY orders, the three C_SLEEP payloads, malformed
packet lengths, busy TX, remote errors, timeouts, late ACKs, concurrent
stop, CHRE and CHREX, FIFO wrapping and faulty positions. The core test
checks 16 preflight refusals without writes and 23 rollbacks without
SCP writes. Platform discovery and devres are mocked. The offline DT
check covers the share, MMIO, GIC, PMIC, GPIO195 and clock parents.
It cannot check LK's dynamic firmware reservation or the actual loader,
clock, PMIC, or hardware response. CRCs are checked against GKI and
the local manager, memory, hub and core exports in Module.symvers.
The Nanohub test uses the staged 4.14 manager types and compares 129
packet lengths with the stock comms.c CRC. It exercises missing sensors,
manager failure, ACK sequence and CRC errors, rejected state changes,
clock filtering, 35 mixed events, backpressure, queue overflow and stop.

The power test models the 077 cold state, seven refusals, 38 injected
I/O failures, four readback mismatches and restoration. The core
test simulates ABIST 36 for each of the 127 valid trim codes at each
frequency, busy clocks, retries, a 300 us timeout and register restore.
The owner test covers meter conflicts, partial acquisition rollback,
a startup fault, calibration-only cleanup, wake source release and
32 concurrent fault and PM races. Simulations cover 16 PM cycles,
failed reference votes and lost retention. The core test also
checks the separate calibration gate, failure invalidation, repeat
measurement and one-shot reset release. The script checks module
aliases, dependencies and selected imports to guard probe separation.

On 079, LK provided a 0x2000-byte loader and 0x106400-byte firmware
inside the dynamic mblock. Hardware returned trims 86/87/86 and
restored the 400 mV selector. The first active test reached system
READY, switched CLK_SW_SEL to 0x402, and stopped at mbox3 bit 12
before logger support. The host test also replays logger INIT
alongside READY, standalone WAKEUP and an unknown command.

On 080, system READY, trim sync, CHRE READY and FIFO configuration
all completed after logger handling was added. The manager detected
ICM40607 accelerometer and gyro, AKM09918 magnetometer, BU27030 light,
TMD2755 proximity and TSL2540 secondary light. The first accelerometer
enable failed with EPROTO before the single-frame WRITE changes.

Runtime DVFS, other SCP IRQ consumers, wake interrupts, factory
configuration and sensor calibration remain open. The standalone Hall sensor on I2C9 uses a separate
interface. Verify HAL enumeration, timestamped events and suspend/resume
on hardware before marking any SCP sensor usable.

## Manual test results on Cezanne

The chre080 retest used the 080 sensor DT and the six-mode hf080
probe. The first command returned a complete single-frame reply.

```
CHRE seq=1 first=1 bytes=15 rx=1 reason=0x1091 len=1 rc=0
```

| Type | Name | Samples | Changes | Flush | Disable |
| --- | --- | --- | --- | --- | --- |
| 1 | icm40607_acc | 16 | 15 | yes | yes |
| 4 | icm40607_gyro | 16 | 14 | yes | yes |
| 2 | akm09918 | 17 | 15 | yes | yes |
| 5 | BU27030_DUP | 1 | value 0 | yes | yes |
| 8 | tmd2755_p | 1 | value 0 | yes | yes |
| 81 | tsl2540_l | 0 in 3 s | unavailable | unavailable | yes |

This verifies data flow through the HF character device for the three
vector sensors. Both single zero readings need a stimulus test.
Secondary light timed out even with the primary light sensor enabled.
After 120 seconds the session stopped with fault=0, readiness returned
to zero and SSHUB returned from 575 mV to the 400 mV selector.
These results describe the bounded session in 8454934.

## Automatic startup on test 081

After delayed module insertion on 080 the automatic owner remained
ready for over 240 seconds, including a display sleep and wake cycle.
All three vector probes passed before and after the cycle. The owner's
wake source was inactive after startup.

On cold boot 081, trim values were 85/87/86. Both READY handshakes,
trim sync and FIFO configuration completed before SCP auto ready at
5.093 seconds. SensorService listed 33 sensors, up from 27. The six
new handles were visible to the Android NDK sensor event queue.

The following sample used 20 ms vector requests and 100 ms requests
for the remaining sensors. All six subscriptions were released.
The delivered events had increasing timestamps for each handle.

| Handle | Sensor | Events in 6.5 seconds | Changes |
| --- | --- | --- | --- |
| 1 | Accelerometer | 321 | 320 |
| 2 | Magnetometer | 325 | 240 |
| 4 | Gyroscope | 321 | 317 |
| 5 | Light | 2 | 1 |
| 8 | Proximity | 2 | 1 |
| 81 | Secondary light | 0 | 0 |

Physical accuracy, factory calibration and the secondary light sensor
remain unverified. No wake IRQ policy or runtime DVFS is implemented.
Active clients may overflow the FIFO during a long sleep. Require a
system suspend success count increase, both SCP PM callbacks returning
zero and continued sampling before claiming suspend and resume support.
The display cycle alone did not increment the system suspend counter.

After the 081 display sleep and wake test the Android queue delivered
321 accelerometer, 325 magnetometer and 320 gyro events without
timestamp errors. Ambient light reported 31 lux and proximity reported
5. The secondary light sensor still produced no events. A telephony
wake lock remained active during the test.

Build ndk-probe.c with the NDK and run the binary under adb shell.

```sh
aarch64-linux-android30-clang -Wall -Werror -O2 cezanne/sensors/ndk-probe.c -landroid -o ndk-probe
adb push ndk-probe /data/local/tmp/
adb shell 'chmod 755 /data/local/tmp/ndk-probe && /data/local/tmp/ndk-probe'
```

The default probe requests the six physical channels. Use
`ndk-probe --extended` for 18 subscriptions including fused sensors,
uncalibrated vectors, step counter, device orientation and NonUI.
Use `ndk-probe --all` to request every Android handle, including both
step detectors. Exit zero requires successful subscriptions and releases.
Each standard vector must also deliver at least 16 samples with changes
and increasing timestamps. Inspect event counts separately for the other
handles, especially signals that require a physical trigger.

## Firmware algorithm channels on 082

The same Cezanne reported 33 Android handles on 4.14.357, 081 and 082.
The kernel HF manager exposed 40 channels on 4.14, six on 081 and 40
on 082. Type, gain, name and vendor match 4.14 for all 40 channels.
The HAL exposes some HF channels indirectly and handles others itself.

The 6.5 second extended probe on 081 failed to subscribe to all six
fusion handles below, plus step counter, device orientation and NonUI.
All nine returned -22. On 082 all 18 subscriptions succeeded. NonUI
returned one event, and the six fusion streams had increasing timestamps.

| Android handle | Sensor | 4.14 events | 081 events | 082 events |
| --- | --- | ---: | ---: | ---: |
| 3 | Orientation | 328 | 0 | 329 |
| 9 | Gravity | 327 | 0 | 328 |
| 10 | Linear acceleration | 328 | 0 | 328 |
| 11 | Rotation vector | 327 | 0 | 328 |
| 15 | Game rotation vector | 326 | 0 | 327 |
| 20 | Geomagnetic rotation vector | 327 | 0 | 327 |

On 082 all 33 handles enabled and disabled during each full scan.
19 delivered events at rest. A second scan spanning a display sleep
transition also received two AOD events, for 20 reporting handles.
The six fusion streams each delivered 324 samples during this scan.
After cleanup, only the original system subscriptions remained active.

The stationary 4.14 and 082 extended runs both received zero events
for step count, device orientation and LUX_B. The HF probe on 081 and
082 received a LUX_B flush completion with no data in three seconds.
Verify physical triggers, accuracy and system sleep separately.
