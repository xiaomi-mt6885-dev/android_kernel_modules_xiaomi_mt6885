# J10 test 092-097 fixed 9 V PD checks

Device: Cezanne (M2006J10C), 6.18.39-android17-6-g17b650a4e41b-ab17093686-4k,
SELinux enforcing, KernelSU `su`. Boot partition unchanged in every step:
`24255d31c5635dfddfb8e82cdf60909985089da855453cae77da5d77e6cfe261`.

| Build | vendor_boot SHA-256 | What changed |
| --- | --- | --- |
| 092 | `c92d9304…` | baseline from `bc3e267` |
| 093 diag | `082f78c7…` | temporary `j10-diag` logging |
| 093 | `cfb244f4…` | PD contract overrides D+/D- and XMUSB350 typing |
| 094 | `e81499f0…` | IRQ path keeps validated type; superseded |
| 095 | `0e1af117…` | IRQ path keeps last validated type, PD battery limit 50.0 °C |
| 096 | `c60e4b8bcdf42d6693f54f7d1edbee35e39998295dae32f459779c15891fcde7` | `usb` psy holds `online` across a short VBUS gap |

## Root causes found on device

* 092 with a fixed 9 V/1.5 A PD charger: TCPM reached `Requesting PDO 1: 9000 mV,
  1500 mA` and `SNK_READY`, VBUS 8.86 V, but AICR/ICHG stayed 500 mA, `usb`
  reported `real_type=USB quick=0` and the battery net current was about
  +0.3 A. Diagnostics showed `xm_raw=0x1` (QC35_OCP → unknown) and BC1.2
  `SDP`; the driver let both veto the PD limit. The stock 4.14 driver
  overrides D+/D- typing while `PD_ACTIVE`, so a negotiated contract must
  override BC1.2/XMUSB350. Without a contract the SDP/CDP veto stays.
* 093, 150.2 s: a single `chrdet_ext_evt` IRQ (poll=false) did not read the
  PD contract, so it fell back to the BC1.2 SDP reading, reported `USB`,
  dropped AICR/ICHG to 500 mA and the ramp restarted after the next poll
  (150.203 s `USB quick=0` → 150.802 s `USB_PD quick=1`).
* The first IRQ fix (094) forced `USB_PD` without validation. With the battery
  at 42.6 °C the poll then rejected the contract on the thermal gate, so 094
  showed `USB_PD quick=1` at 92.445 s and `Unknown quick=0` at 92.977 s.
  095 keeps the last poll-validated type and limits on the IRQ path instead.
* The PD battery temperature limit is 50.0 °C (requested change from the
  40.0 °C in the 092 checklist; `mt6360_j10_battery_ok(true)` `temp < 500`,
  boundary 49.9 °C allowed, 50.0 °C blocked).

## Device results

095, first 9 V attach at 100.56 s (sampler, 1 Hz):

| uptime | AICR/ICHG | IBUS | VBUS | battery net | battery temp | junction | usb |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| 102.03 s | 500 mA | 420 mA | 8.93 V | −0.39 A | 40.6 °C | 48 °C | `USB_PD quick=1` |
| 104.12 s | 700 mA | 598 mA | 8.91 V | +0.17 A | 40.6 °C | 50 °C | `USB_PD quick=1` |
| 105.85 s | 1100 mA | NA | 8.88 V | +0.85 A | 40.6 °C | 52 °C | `USB_PD quick=1` |
| 107.67 s | 1300 mA | 920 mA | 8.86 V | +1.22 A | 40.7 °C | 52 °C | `USB_PD quick=1` |
| 109.33 s | 1500 mA | 960 mA | 8.85 V | +1.40 A | 40.7 °C | 54 °C | `USB_PD quick=1` |

`j10-mi` stayed `online=1 type=USB_PD quick=1 mv=9000` from 102.42 s to
220.96 s with no `USB`/`Unknown` flicker. Over the window: VBUS max 8.93 V,
battery max +1.405 A, battery temperature max 41.7 °C, junction max 62 °C. Unplug at ~221.0 s. Re-plugs
between 225 and 243 s reached `USB_PD quick=1` again (227.17 s, 236.58 s,
241.12 s). PC attach at 249.2 s: PD 5 V/3 A, `SDP`, `real_type=USB quick=0`,
AICR/ICHG 500 mA, battery net −0.85…−1.1 A. No `limit update failed` or
`Failed to restore safe AICR` in dmesg.

093 (40.0 °C gate): clean ramp 500→700→1100→1300→1500 mA between 148.77 and
157.58 s, battery net +1.40 A; at 262.5 s battery reached 40.0 °C and the
driver dropped AICR/ICHG to 500 mA with VBUS still 9 V (thermal fallback,
no error); PC re-attach at 279.3 s gave SDP 500 mA.

## Double charging animation on 9 V plug

TCPM log at the 9 V plug shows the source cycling VBUS by itself: `VBUS on`
100.401 s, `VBUS off` + `CC2: 5 -> 0` 100.599 s, `VBUS on` again 101.426 s.
A later plug: `j10-mi` `online=1` 352.407 s, `online=0` 352.408 s, `online=1`
353.748 s; Android `MiuiChargeManager` reported `isPlugged: 2` → `0` →
`2` (21:00:44.29, 44.45, 45.13), so the animation and the sound played
twice. PC attach shows no such dip. The dip length was 1.0–1.34 s.

096 adds a 2000 ms hold on the `usb` power supply `online` in the Cezanne
`j10-micharge` patch (`cezanne/charge/pd/j10.patch`): a raw offline shorter
than the hold neither publishes `online=0` nor drops the published type, and
a real unplug is published after the hold. Device check: 9 V plug at
107.05 s, raw dip 107.10–108.11 s, `usb` `online` stayed 1 and `j10-mi`
logged a single `online=1`; ramp reached 1300 mA (+1.21 A) before the
unplug at 116.19 s; the unplug was published at 118.45 s (2 s later). PC
re-attach at 118.91 s. Android `isPlugged` went `2` (PC) → `0` (27.003) →
`2` (27.159) only once for the 9 V plug, and `Quick Charge type = 1` at
29.387, `= 0` at 36.405.

## Screen-doze sustained 9 V window (096 + window sampler)

Sampler `/data/local/tmp/window-097.sh` (1 Hz, reads took ~1.5 s per row),
started on PC SDP (295 s), 9 V charger plugged at ~320.8 s, unplugged at
~495.8 s, PC re-attached at 499.5 s. Screen was put to Doze/AOD during the
9 V window (backlight 271, later read back as `mWakefulness=Dozing`).

* Attach: PD 9 V contract (`9000000/1500000`, online=1) from 323.34 s to
  493.97 s; `usb` `USB_PD quick=1 mv=9000` from 323.75 s; AICR/ICHG
  ramped 500 → 1500 mA by ~340 s. (j10-mi published `online=1` once at
  321.795 s; the PC unplug was held 2 s by the 096 hold.)
* Limits over the window: AICR/ICHG 1500 mA, VBUS 8.76–8.79 V, IBUS
  932–1030 mA, battery net +1.38…+1.40 A, battery temp 41.2–41.3 °C,
  junction 54–58 °C. No `limit update failed` / `Failed to restore safe
  AICR` and no PD drop.
* CAR integral, 329.22 → 493.97 s: `coulomb_get` −311 → +324 (0.1 mAh
  units), ΔCAR 635 = 63.5 mAh over 164.75 s → **average net current
  ≈ 1388 mA**, matching the per-sample battery current (~+1.39 A).
* Unplug at 495.79 s: `j10-mi` `Unknown` 496.008 s, published offline at
  498.024 s (2 s hold); PC attach 499.50 s gave 5 V PD / SDP, AICR/ICHG
  500 mA, battery net −0.65…−0.86 A; CAR 330 → 273 over 496–533 s
  (≈ −0.57 A average net drain).

## Suspend/resume on the 9 V charger: not exercised

`/sys/power/suspend_stats/{success,fail}` were 0/0 for the whole 096 boot
and dmesg had no `PM: suspend` / `suspend entry` lines. A direct check in
the current state (screen off twice, 25 s and 40 s) left
`mWakefulness=Dozing` with the `dream:doze` wake lock held and the display
suspend blocker active; the device never entered kernel suspend (AOD on).
So the "suspend" phase only covered Doze, not STR; suspend/resume with a
live PD contract is still untested.

## Not verified in this round

* User confirmation of the on-screen animation and sound count on 096 —
  confirmed by user: "只响一次" (single animation and single sound).
* True kernel suspend/STR on the 9 V charger (only Doze was reached; see
  above). Needs AOD off / screen fully off with no sampler running.
* Sustained 9 V window with the screen truly off (measured window was
  Doze/AOD).
* Natural thermal fallback at the 50.0 °C gate (not reached; max battery
  temp 41.7 °C on 095/096; the 40.0 °C gate fallback on 093 is recorded
  above).
* Non-PD 5 V DCP charger.
* Whether stock 4.14 shows the same two attach animations on this charger.
