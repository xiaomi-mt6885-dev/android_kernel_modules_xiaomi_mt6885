# Cezanne MT6360 5 V input policy

From the modules root, run `bash cezanne/charge/test.sh`. Pass a merged
DTB as the first argument to check the board, XMUSB350, VBUS ADC and OVP
wiring. The test compiles the driver's register helpers, detection logic
and PM callbacks against mock hardware with undefined-behavior checks.
It requires a host C compiler and, for the DTB checks, fdtget.

The MT6360 driver uses VBUSDIV5 from the MT6360 ADC. It only reads the
XMUSB350 status word on the existing unbound 9-0035 client. Loading the
standalone XMUSB350 monitor will prevent a rise above the USB ceiling.
The driver never switches D+/D- on J10 or requests a higher voltage.

The USB ceiling is 500 mA. The driver retains a lower boot limit and
honors a lower input_current_limit across cable changes. The smallest
representable setting is 100 mA. A request below that returns ERANGE.
Use the charger's ONLINE control for force sleep.

On J10, constant_charge_current_max reports 2 A. A write above 2 A to
constant_charge_current (ICHG) returns ERANGE and leaves the existing
setting untouched. Requests from zero through 100 mA select 100 mA as
before. Cable changes and the input ramp preserve a lower ICHG setting.
The driver reports the actual ICHG register even if firmware has left
it above the ceiling. In that case the input ramp remains disabled.

For a higher input ceiling, both detectors must agree on DCP or CDP. The
battery must be present, healthy and between 15 °C inclusive and 42 °C
exclusive. VBUS must be 4.75–5.25 V. The charger must be charging with
no OTG, force sleep, MIVR or thermal regulation active. The driver checks
that CV is at most 4.45 V and ICHG at most 2 A. It never automatically
increases either setting. After two stable samples, the input ceiling
can rise in 500 mA steps at two-second intervals up to 1.5 A. A bad
sample under load returns to the USB ceiling with a 30-second holdoff
for voltage, battery or charger safety checks. Suspend also drops the
limit because that stops active monitoring.

## Charging state and current

On J10, battery status follows MT6360 charge progress. Check CHG_EN,
force sleep and OTG while progress is reported. A disabled or faulted
charger reports Not charging. Missing VBUS reports Discharging. A register
read failure yields Unknown. The existing detector poll sends a change
event for charge termination, faults and recovery even with stable VBUS.

The fuel gauge reports signed net current separately. A USB host may
supply less power than the system consumes. Check current_avg and the raw
CAR accumulator to measure the difference. When the average is zero or
negative, time_to_full_now is zero. Android charge_counter follows the
gauge UI estimate with 0.01% resolution. Use raw CAR for short intervals
between battery algorithm updates.

## Hardware acceptance

Check disconnect, a PC USB port and a known 5 V charger, each under
display load and at idle. Verify the reported USB type, charger online,
input_current_limit, input_voltage_limit, constant_charge_current and
constant_charge_voltage. Compare battery temperature, current_avg and
mtk-gauge/coulomb_get over time with the MT6360 VBUSDIV5 and IBUS readings
using each channel's live raw value and scale. CURRENT_MAX exposes
the programmed ceiling while connected. Actual input current and net
battery current require separate measurements.

On a PC, confirm enumeration and an input ceiling at or below 500 mA.
On a dedicated port, verify both detectors, the ramp and the fallback
on unplug. Check suspend and resume, then switch back to the PC. A
passing host test does not establish charging speed, real detector
agreement or live thermal behavior.

## J10 v4 observations

Build 069 read LK battery ID 2 and the XWD profile with five temperature
bins. The pack is rated at 4500 mAh. The temperature input measured
1022 mV at a 2809 mV reference and the driver reported about 37 °C.
The phone enumerated on a PC as SDP. The input limit and programmed
charge current were both 500 mA. Measured input current was about 420 mA.
The voltage limit was 4.35 V and input regulation was set to 4.5 V.

At idle with the display off, the gauge accumulator advanced by 3.0 mAh
in 235 seconds, equivalent to 46 mA into the battery. Under display load,
the pack could supply additional current. Android then reported the USB
connection with a battery status of Not charging. Use the raw gauge
accumulator for this test because charge_counter is estimated from SOC.

DCP and CDP transitions have only been exercised with the mock hardware.
High voltage operation and the charge pump are outside this driver.

### Status regression on a USB host

In a six-minute trace on 074, 18 of 36 readings showed Not charging
while MT6360 reported Charging. Build 076 on the same 500 mA SDP
matched the chip on all 24 samples in the initial trace. This included
one deliberately suspended input. A separate check of the same transition
showed Android battery status 2, 4, 2 and SystemUI mCharging true, false,
true. VBUS remained present and both current limits stayed at 500 mA.
These checks exercise status reporting only. They do not establish a
positive net charge, dedicated-port performance or high voltage charging.

## J10 coulomb counting

Run `CC=gcc bash cezanne/charge/test-soc.sh` and repeat with Clang. The
test extracts the production interrupt handlers and steps the accumulator
in both directions across 1001 effective capacities. It also exercises
stale interrupts, the one percent step cap and low battery tracking.

The interrupt thresholds select sampling times. A low interrupt can
represent only half a percent of effective capacity. Scale both directions
by Quse in 0.1 mAh and take the difference of rounded endpoints at the
same Quse. For 4396.5 mAh the old 21.9 mAh discharge and recharge replay
gave 11.00%, 10.00%, 10.49%. The J10 path gives 11.00%, 10.50%, 11.00%.

On 083, reducing the PC input ceiling from 500 mA to 100 mA produced
two hardware interrupts at CAR -219 and -439. Android held 27% through
the first and showed 26% after the second. The input ceiling returned
to 500 mA. Charging direction symmetry was tested in the replay only.

## Keeping the displayed battery level across boots

The MT6359P RTC provider exposes AL_HOU and AL_MTH high bytes as two
one-byte NVMEM cells at offsets 0 and 1. The first tracks pack continuity.
The second stores the displayed percentage in bits 0–6 with bit 7 set
when valid. The PMIC CON0 field holds the independent internal SOC.
The merged DT checks in `cezanne/pack.py` verify the cell references,
order, byte lengths and RTC module load order.

J10 uses the RTC snapshot taken by initial_set(). A valid displayed 0%
is distinct from a failed read. If CON0 is missing or above 100, use the
valid displayed value to seed the internal estimate. Ignore invalid RTC
bytes or a pack change and leave those cells untouched until the RTC is
initialized. Run `CC=gcc bash cezanne/charge/test-rtc.sh` and repeat with
Clang to exercise every RTC byte, CON0 field and pair of validity flags.

On the same phone, 4.14 showed 27% (BMS raw 2706). Build 082 could not
locate the cells and showed the internal 42% despite RTC bytes 60 9b 80.
Build 083 read 27% and kept 42% internally. After 43.9 mAh net discharge
the displayed value reached 26% and the bytes changed to 60 9a 80. Build
084 then booted with UI 26% and CON0 40%. Android reported 26% as well.
No RTC bytes or Android battery levels were injected. The zero and
invalid cases have only been tested on the host. These checks do not
measure pack aging, cycle count, charge efficiency or fast charging.

## Usable charge and battery type

Run `CC=gcc bash cezanne/charge/test-pack.sh /path/to/merged.dtb` and
repeat with Clang. The optional DTB identifies the board. The replay
checks 1001 effective capacities at all 10001 UI values and rejects
unavailable or invalid gauge data. J10 reports Li-poly throughout
updates, matching the battery type in the J10 board driver.

The DS28E16 page 2 result of 512 on this phone has no independent
lifetime history to validate it. Both kernels used the same conversion
and a valid CRC checks only the transfer. The J10 battery returns ENODATA
for cycle_count until the optional GM30 import succeeds. No persistent
pack or calibration data is changed.

The gauge's temperature-dependent Quse in
0.1 mAh supplies charge_full and time_to_full_now. charge_counter scales
that estimate by the unrounded UI percentage. The design rating remains
4500000 microamp-hours. The kernel gauge starts with a unity aging
factor. Its usable charge estimate can differ from 4.14. It does not
establish long-term wear or restore a learned aging model.

On 086c the RTC and Android both kept 21% across the 086a reboot.
With CON0 at 31% the usable charge was 4400900 microamp-hours, the
remaining charge was 924189 microamp-hours and the design rating stayed
at 4500000 microamp-hours. Android read the same remaining charge and
Li-poly chemistry after startup. The battery uevent omitted cycle count
and direct reads returned ENODATA. The vendor cache remained unchanged.

## Measuring USB input

The MT6360 charger exposes VBUS and IBUS as voltage_now and current_now
in microvolts and microamps. The measurements come from VBUSDIV5 and
IBUS on the MT6360 ADC. The input ceiling remains current_max. The
battery's current_now measures net cell current. Check that the cable
is present and that the input ceiling stays stable during an IBUS read.
An invalid conversion or a changing ceiling returns ENODATA.

On J10 build 086a, the PC connection was an SDP. VBUS read 4818750 uV
(771 x 6250) with IBUS at 417500 to 420000 uA (167 to 168 x 2500)
under the 500000 uA ceiling. Lowering input_current_limit to 100000
gave 38000 uA (20 x 1900). Restoring the original 500000 ceiling
restored 420000 uA in the first sample at 450 ms. Net battery current
was still negative under the running system load. This test covers a
PC connection only. It establishes neither DCP ramp-up nor higher-voltage
fast charging.

## Comparing GM30 and the pack counter

Run `bash cezanne/charge/test-gm30.sh` on the host. For a read-only J10
check from a POSIX shell with a single target, run
`adb shell sh < cezanne/charge/read-gm30.sh`. The script identifies the
device and prints the vendor property independently of the GM30 result.

* If the shell can read /mnt/vendor/nvcfg/fg/old_fg_data, the script checks
  the 216-byte record and its four header words (88, 764, 216, 1). The
  saved bat_cycle and signed bat_cycle_ncar are little-endian words at
  0x28 and 0xd0 in this ROM. A malformed record fails the check.
* If the snapshot is inaccessible on 4.14, the script reads the most recent
  GM3_old_data or FGADC sample in the kernel log. This requires permission
  to read dmesg. A missing or incomplete last sample fails the check.
  This output describes a logged value. It cannot establish freshness.

On this device the 086d snapshot contained 362 and -6137. The vendor
fuelgauged process was restarting, so these were saved values from an
earlier boot. On reboot to 4.14.357 the kernel reported a CRC-checked
pack count of 512 at 2.17 s. At 13.98 s fuelgauged restored 362 and
-6137, and the kernel logged matching GM30 counts of 362. By 27.69 s
a new GM3_old_data line contained 362 and -10006. Subsequent FGADC lines
still showed 362. The discharge threshold was 44071 in 0.1 mAh units.

The local 4.14 reference routes battery, bms and batt_verify count reads
to one cached DS28E16 result. All three exposed 512 on the phone and
persist.vendor.sys.cyclecount also held 512. The local reference and
the booted 4.14 build have different revisions. These matching values
do not independently verify pack history. The GM30 algorithm can lose
history on reset or while offline. Neither count is a verified lifetime
total. The diagnostic never changes a property, the saved record or
the chip counter.

## Checking cycle reporting before a v4 test

Run the source check with a host GCC or Clang and UBSan. The two optional
arguments also inspect the merged board and the actual contents of the
v4 vendor boot image. Use the output directory from the v4 build.

```sh
CC=gcc python3 -B cezanne/charge/test-cycle.py
CC=clang python3 -B cezanne/charge/test-cycle.py --dtb "$OUT/merged.dtb" \
    --vendor-boot "$OUT/v4-current/vendor_boot.img"
```

The host harness compiles the cycle property case from the battery
manager and the actual GM30 import and reporting functions. An unseeded
J10 must return ENODATA without replacing the caller's value. Other boards
retain their existing weighted gauge behavior. The image
check verifies the kernel gauge references and RTC ordering, and scans
the modules for the legacy reader even when linked into another module.
It rejected the 086a battery module and accepted the 086d and 087 images.
It cannot validate lifetime cycles or predict vendor UI behavior.

## Cezanne 4.14 GM30 reporting

The Cannon 4.14 reference at bd75cef17de4 passes FG_SET_BAT_CYCLES to
gm.bat_cycle. Both power supplies report that value directly. The separate
FG_SET_NCAR command carries partial discharge, in 0.1 mAh. A genuine GM30
count of zero or 512 must still pass through.

The optional j10-gm30-4.14.patch targets the Cezanne reference at
40deaee23c02329842d7540dca83886ea1ef40a7. It returns ENODATA until the
first nonnegative GM30 report, including on the Maxim BMS variant. It
removes the automatic chip decrement on a GM30 update. The independent
Maxim diagnostic, the vendor property and NV files are left alone.

Run the host checks from the modules root. Use a disposable, clean copy
of the 4.14 source for the object build. Keep the stock reference intact.

```sh
CC=gcc python3 -B cezanne/charge/test-gm30-4.14.py ../stock
CC=clang python3 -B cezanne/charge/test-gm30-4.14.py ../stock
patch_path="$PWD/cezanne/charge/j10-gm30-4.14.patch"
cd "$J10_414_COPY"
git apply --check --whitespace=error-all "$patch_path"
git apply --whitespace=error-all "$patch_path"
d=drivers/power/supply/mediatek/battery_cezanne
bash build.sh "$d/mtk_battery.o" "$d/mtk_battery_core.o"
```

Both objects compiled with the J10 user defconfig. No image was flashed.
The installed 4.14 kernel identifies as 8adaba0b0ad8, a different revision.
This patch is separate from the ACK build.

## Signed discharge across a warm restart

The MT6359P may retain a negative CAR. Seed the J10 software accumulator
from the first successful reading, as in Cannon's GM30 initialization.
Keep zero as a valid origin. After a CAR reset, sample the new origin
again. Latch, register and trim errors cannot establish an origin.

Run `CC=gcc bash cezanne/charge/test-car.sh` and repeat with Clang.
The 086a replay starts at -1212 and resets before -221, -441 and -662.
The total reaches 66.2 mAh, excluding the 121.2 mAh from before boot.
The test also injects I/O faults and checks the legacy paths. This
accumulator is separate from hardware NCAR and completed GM30 cycles.

## Restoring saved GM30 cycles on 6.18

Build the [v4 images](../build-v4.md) with `J10_GM30_RESTORE=1` for this
test. The default build has no import node. The 088 early loader could
not search the vendor mount under enforcing SELinux. The 089 loader has
no GM30 code. The v2 KernelSU module supports Cezanne 6.18 with an opted-in
MT6359P kernel gauge. The boot hook waits up to 20 seconds for the
record and import node. The service hook watches boot completion for
up to 180 seconds and tries the same guarded hook 25 seconds later.
Both skip a valid cycle count, disabled or removed modules and safe mode.
They make no policy, partition overlay or property changes.

Run from the modules root with a fresh ZIP path. The builder uses
aarch64-linux-gnu-gcc with static libc, readelf and Python 3. Verification
rebuilds the importer with the same toolchain and checks every ZIP entry,
permission and byte. Only the ZIP goes into the existing KernelSU manager.

```sh
m=cezanne/charge/gm30-ksu
zip="$OUT/cezanne_gm30.zip"
bash "$m/test.sh"
bash cezanne/charge/test-restore.sh
python3 -B "$m/build.py" "$zip"
python3 -B "$m/build.py" --verify "$zip"
python3 -B cezanne/charge/test-cycle.py --gm30-restore \
    --dtb "$OUT/merged.dtb" --vendor-boot "$OUT/v4-current/vendor_boot.img"
```

The importer reads `/mnt/vendor/nvcfg/fg/old_fg_data` twice, checks its
owner, permissions, layout and saved Quse, and writes one line to
`/sys/class/power_supply/mtk-gauge/gm30_restore` (0200). The three fields
are completed cycles, signed partial NCAR and the estimated discharge
threshold in 0.1 mAh. For this ROM, the threshold is word 32 (Qmax)
times word 7 (aging factor), divided by 10000 and rounded down. The
two load factors apply only to the Quse consistency check. This estimate
can differ from the threshold last programmed by the vendor algorithm.

The driver checks the RTC, plug state, calibration and live NCAR. The
PMIC already includes the partial discharge. Each full threshold of
continuous negative NCAR adds one cycle to the saved baseline. A second
import returns EALREADY. A known discontinuity invalidates the history
for the boot, including a rollback observed on the first import. A
transient register read failure leaves the history intact. Each invocation tries the importer at most once. Disable or uninstall the module and reboot to
remove the import. The driver keeps the imported data in memory only.

A saved record cannot prove the battery's lifetime history. In particular,
if the PMIC has already crossed a threshold before import, an unchanged
record cannot establish which cycles were saved. The driver declines the
import. It never resets NCAR or updates the vendor file, Maxim counter or
persistent property. The 4.14 vendor fuelgauged protocol remains unsupported
by this 6.18 kernel gauge.

On 089 the first automatic import occurred at 60.18 s with 362 cycles,
NCAR -11054 and an estimated threshold of 43921. The battery node, uevent
and Android healthd agreed. The vendor property stayed at 512. A repeat
write returned -114 (EALREADY) and the next three samples stayed at 362.
The saved record had the same SHA-256 before and after the test. SELinux
remained enforcing. Threshold crossings and simulated resets were checked
in the host tests.

A second 089 boot restored 362 at 61.58 s with NCAR -11116 and the same
threshold. Before each import the node returned ENODATA and healthd
logged its initial zero. These were consecutive warm boots on one pack.
