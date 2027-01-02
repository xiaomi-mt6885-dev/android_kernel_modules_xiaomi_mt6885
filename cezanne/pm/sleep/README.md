# J10 system suspend history

The optional 6.18.39 module `j10-sleep.ko` records the last eight paired
system suspend notifications, newest first. It keeps cumulative counts
and a sum of accepted sleep intervals since module insertion. The module
does not request a transition, keep the system awake, touch registers,
enable a clock, configure a wakeup device or write to firmware.

The 4.14 MT6885 logger in
`drivers/misc/mediatek/lpm/modules/debug/mt6885/mt6885_logger.c` keeps AP
and 26 MHz shutdown counters using SPM. This module uses the Linux time
sources behind `kernel/power/wakeup_reason.c` and adds the furthest PM
phase reached, repeated machine cycles and a history. Hardware residency,
wakeup IRQ decoding and the SPM counters remain separate work.

## Reading a capture

After manual loading on a matching J10, the root-only, read-only file is
`/sys/module/j10_sleep/parameters/history`. No automatic loading alias
is supplied. Each record spans the notifier's PM_SUSPEND_PREPARE and
PM_POST_SUSPEND callbacks. Earlier request failures and notifier vetoes
before this module are invisible. Unloading or rebooting clears history.

- `end_mono_ns` and `active_ns` use CLOCK_MONOTONIC. `sleep_ns` is the
  change of the kernel's boot offset over the interval. Sampling the
  offset directly avoids treating the delay between reading two clocks
  as a small sleep. Active time includes freezing and resuming tasks.
- `target` comes from the end of suspend_enter or from machine_suspend.
  A freezer failure can leave it unknown. The initial suspend_enter trace
  precedes the transition mutex and might belong to a rejected caller.
  The PM target variable is normally ON at both notifier boundaries.
- `reached` tracks the furthest phase started. A noirq record only shows
  that the kernel reached device suspend without IRQs. It cannot identify
  the failing driver. `entries` counts paired machine_suspend events. The
  s2idle implementation may repeat the pair or find a wake pending.
- `early` indicates no machine pair and zero sleep time. `zero` means at
  least one pair with zero accounted sleep. `timed` requires a complete
  pair and positive time. Only timed records increase total_sleep_ns.
  A mem target or a timed entry cannot prove deep sleep, AP power loss,
  successful platform suspend, or low battery drain.
- `invalid` covers unmatched machine events, a changing target, bad clock
  deltas, a positive delta without a machine pair or accounting overflow.
  Ignore its timing fields. A duplicate prepare drops the pending interval
  and increments lost_prepare. A post without a prepare increments
  unmatched_post. Neither counter adds to pairs.

The event callback runs under a raw spinlock and may run while timekeeping
is stopped. It only handles trace metadata. The two time samples are
taken in the blocking PM notifier. The reader copies the ring under the
lock and formats the copy after releasing the lock.

## Offline verification

Run from the modules checkout. The prepared ACK tree defaults to
`$HOME/cannon/gki-6.18.39`. The stock source is expected at `../stock`.

```sh
export J10_SLEEP_OUT=../out/j10-069/all106/pm
bash cezanne/pm/sleep/build.sh
bash cezanne/pm/sleep/test.sh ../out/j10-069/all105/sco-lk/merged.dtb ../out/j10-069/all105/read104.dtb
(cd "$J10_SLEEP_OUT" && sha256sum -c SHA256SUMS)
```

The 106 build passed the pinned import check, ABI allowlist and 18 symbol
CRC checks. It exports no symbols and declares no module dependencies.
No vmlinux was available for optional BTF generation. Both ACK DTs passed
the machine check. The stock 4.14 DT lacks the ACK board compatibles.

GCC and Clang UBSan run the actual callbacks and formatter against mocked
kernel interfaces. The test compares 12,288 intervals with the original
4.14 last_suspend_time_show using simultaneous simulated clock samples.
It covers three targets, one to eight machine cycles per attempt, seven
early scenarios, rejected requests, time regression, malformed traces,
counter overflow, ring rollover, initialization failure and cleanup.

Real trace delivery, module lifecycle under concurrent system sleep,
firmware handoff and physical power consumption remain untested. The
first device comparison should correlate a before/after capture with
the standard last_suspend_time, last_resume_reason and suspend statistics.
Use an independent power measurement for claims about current draw.
