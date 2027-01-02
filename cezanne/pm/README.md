# Cezanne MT6885 power diagnostics

From the modules checkout, use an isolated output directory for the selected
GKI and merged device tree. The defaults are `../out/pm069` and
`$HOME/cannon/gki-6.18.39`. Override `GKI_ROOT` to use a different matching
common tree, prepared output, clang toolchain and downloaded Module.symvers.

```sh
export PM_OUT=../out/j10-069/pm077
bash cezanne/pm/test.sh ../out/j10-069/combo077/merged.dtb
bash cezanne/pm/build.sh
```

The host tests compare the resources with `../backups/live.dtb`. They run
the actual C helpers under UBSan with a simulated v1 owner and simulated
clock registers. The clock test extracts the original MT6885 frequency
calculation from `../stock` and compares all 15 supported divider settings
over five post-dividers and 255 nonzero DDS inputs. The external module
build checks imports, KMI allowlist, prebuilt symbol CRCs, aliases and
assembly. Hardware access and device behaviour require separate validation.

## Supply readings

Run `sh check-rails.sh` in an authorized device shell. The script reads
the live board compatibles and enumerates the existing regulators by name.
It requires four unique rails and takes two full sets of readings. For each
voltage sample both `state=enabled` and `status=on` are required before
and after the read. These checks matter on MT6315. Its get_voltage_sel
returns a programmed selector when DA reports an inactive converter.
MT6359P uses the DA selector and a separate status register. The script
uses their existing regulator drivers. It neither acquires ownership of a
device nor changes its configuration.

The readings are selector values and can only describe two sampling instants.
They cannot establish analog regulation under load or voltage tracking during
a transition. One 077 observation supplied to the host test has PROC1 at
650000/750000 µV and PROC2 at 1000000/1000000 µV. Both satisfy the stock
0–250000 µV SRAM differential. PROC1 is below the 850000 µV floor used
when the AP selects a **target** in the non-hybrid path. Hybrid startup
reports the observed value in 10 µV units. Do not raise this sample to
the AP floor or use the test numbers as defaults. A lower reading needs
separate investigation before enabling voltage control.

## CPU clock snapshot

`j10-cpufreq-status.ko` provides a root-only read on a matching J10.
Loading the module performs no MMIO. In a privileged device shell with
the matching module already loaded, take an individual sample with

```sh
cat /sys/module/j10_cpufreq_status/parameters/snapshot
```

The getter checks the two translated OF ranges before mapping small
windows over the PLL and divider registers. Each read samples each
register at most twice, then unmaps both windows. There is no polling,
clock request, voltage change, platform binding or CPU policy registration.

LL, L and CCI refer to the little, big and interconnect PLL settings used
by stock. They indicate programmed clock rates in kHz. Clock gating, CPU
activity, effective throughput and power consumption need independent
measurements. A changing register returns `changing` for that domain.
An undocumented divider, non-ARMPLL mux or zero frequency returns
`khz=unknown` with the raw words. Reading the file itself wakes the CPU.

### Stock CPU frequency sources

* Under `drivers/misc/mediatek/base/power/cpufreq_v1/src/mach/mt6885/`,
  `mtk_cpufreq_platform.c` maps `mediatek,apmixed` and `mediatek,mcucfg`.
  `prepare_pll_addr` selects the three register pairs used by
  `get_cur_phy_freq`. The divider fields and integer rounding follow
  `_get_cpu_clock_switch`, `_cpu_freq_calc` and `pll_to_clk`.
* The hybrid DVFS control path is separate. `mtk_cpufreq_hybrid.c`
  selects resource 1 on `/dvfsp@0011bc00`, registers a CPU DVFS IPI and
  initializes SRAM tables. With `change_flag=0` the DT tables are
  inactive. Stock selects silicon-specific tables using devinfo word 7.
  The snapshot leaves these resources untouched.

## MCUPM v1 integration boundary

`j10_mcupm_v1_snapshot` is a helper for the owner of the initialized v1
mailboxes. It has no loader hook, sysfs endpoint, OF match table, direct
mapping, polling or power-management actions. The owner must call it from
process context while the mailbox is active, outside probe and outside the
device lock, passing its own `mcupm_mbox_read` callback. It returns a negative
errno for invalid resources, an unbound or busy owner, a failed read or an
unknown state. It requests exactly one 32-bit word from mailbox 3, slot 8.
Only INIT_FINISH (2) and WAIT (3) set `task_ready`.

The 069 package lacks that owner. Loading the helper alone produces no sample.
Do not infer CPU idle eligibility from a sample. The original platform gates
CPU power-down on a separate handshake, boot delay and hotplug callbacks.

### Stock MCUPM sources

* `drivers/misc/mediatek/mcupm/mt6885/Makefile` selects v1. Its local
  `mcupm_driver.h` disables DRAM access. The v1 driver maps the named
  mailbox SRAM and registers IRQs and IPI endpoints during probe.
* `drivers/soc/mediatek/mtk-mbox.c` reads under the mailbox lock using
  four bytes per slot. The J10 `mbox3_base` range starts at 0x1031fec0
  and spans 0xa0 bytes. TASK_STA is at offset 0x20. This is the macro
  value in `lpm/modules/include/mt6885/mtk_lp_plat_apmcu_mbox.h`. A
  nearby historical comment incorrectly calls it slot 9.
* `drivers/misc/mediatek/lpm/modules/platform/mt6885/mtk_lp_plat_apmcu_mbox.c`
  reads TASK_STA before notifying AP readiness. The read path itself does
  not enable clocks or request a power domain. That sequence relies on a
  probed v1 owner. There is no evidence establishing the safety of an
  independent physical read when the owner is absent.

## MT6885T hybrid DVFS tables

`j10-dvfs.ko` prepares the two static firmware tables in ordinary RAM. A
privileged read of `/sys/module/j10_dvfs/parameters/profile` prints all 48
nominal rates in firmware order. It makes no hardware accesses. For an
eventual v1 owner, `j10_dvfs_prepare()` builds the tables and
`j10_dvfs_index()` selects the lowest available CPU frequency at or above
a positive target. Check both return values. A negative index must never be
written as an unsigned firmware request.

The selector accepts Cezanne, MT6885, DVFSP resource 1 at 0x11bc00 with
size 0x1400, state 1 and change_flag 0. LK populates the little-endian
`/chosen/atag,devinfo` at boot. The saved live tree has 220 words. The low
byte of data[7] is 0x10, selecting CPU_LEVEL_2, MT6885T. A missing tag,
unsupported bin or DT override fails closed. Do not insert a copy of the
live tag into a packaged DTB. The static LL, L and CCI ranges for this bin
are 500–2000, 730–2600 and 520–1540 MHz. These are nominal OPPs before
EEM changes. The inactive DT B-table tops out at 2200 MHz.

`test.sh` compiles the stock level selector, `cpuhvfs_pvt_tbl_create` and
`_search_available_freq_idx` against mock memory. It compares all 576 PVT
bytes including four terminators, both 256-byte CCI maps and the independent
frequency and voltage definitions in `mtk_cpufreq_opp_table.h`. The CCI
range in 4.14 uses the last word address 0x119c as its end, requests 508
bytes and fills 512. The reference test supplies 512 bytes. The complete
range is [0xfa0, 0x11a0). The packed PVT occupies [0x10, 0x250). These are
separate regions within the firmware repository.

Before actual DVFS, the stock order in `cpufreq_v1/src/` requires work on
the following components.

1. An initialized MCUPM v1 transport owns the five mailbox windows. CPU
   DVFS uses mailbox 1, four-word TX at slot 0 and four-word RX at slot 20.
   RX also carries asynchronous frequency reports. Handle transport
   failures and timeouts before publishing any cpufreq policy.
2. `mtk_cpufreq_hybrid.c` initializes repository guards, cluster limits
   and PVT/CCI data ahead of IPI_DVFS_INIT_PTBL. It sends argument 0 for
   INIT_PTBL. The later IPI_DVFS_INIT uses the CPU level.
3. Between those requests, `mtk_cpufreq_main.c` calls
   `cpuhvfs_set_init_volt`. LL and CCI share MT6315 6_vbuck3 and MT6359P
   vsram_proc2. L uses 6_vbuck1 and vsram_proc1. Stock passes actual
   regulator readings in 10 µV units. DT names alone cannot establish
   that these supplies are bound or that voltage tracking is functioning.
4. The remaining driver needs cluster transitions, scheduler-assist
   configuration, live index reporting, thermal limits and validation of
   voltage and clock changes. The 6.12 MT6873 driver speaks a different
   initialization protocol and expects DT OPP v2 and an EEMSN channel.

### Mailbox layout and dry run

The original `cezanne_user_defconfig` enables MCUPM and leaves CPU MSSV
off. MSSV changes the command numbering. Confirm that the firmware matches
the build before use. `j10_dvfs_v1_plan` checks the board, LK bin and two
distinct supply snapshots supplied by an owner. It prepares a dry run in
ordinary RAM with invalid sentinels on error. No transport consumes this
structure. The five four-word messages follow the order below.

| Phase | Command | Arguments |
| --- | --- | --- |
| INIT_PTBL | 0 | 0, 0, 0 |
| INIT_VOLT_SETTING | 6 | 0, PROC2, SRAM2 |
| INIT_VOLT_SETTING | 6 | 1, PROC1, SRAM1 |
| INIT_VOLT_SETTING | 6 | 2, PROC2, SRAM2 |
| INIT | 1 | CPU_LEVEL_2, 0, 0 |

An eventual owner must collect fresh samples after INIT_PTBL, synchronize
each reply, and abort on transport failure. Replaying the table as a bulk
write is unsafe. No response format or success code has been verified on
hardware. In stock `dvfs_to_mcupm_command`, the local ack_data is initialized
to zero and the receiver is a separate four-word cpufreq_buf. A zero return
from a transport alone cannot prove firmware acceptance.

Stock `mcupm/mt6885/mcupm_ipi_table.h` defines five 160-byte windows.
Each has 20 TX and 20 RX slots of four bytes. Their interrupt set, clear,
send and receive addresses are shared. A v1 owner must map these shared
addresses once, prepare all receive buffers and completion state before
requesting the five named interrupts, and handle cleanup on every failure.
The J10 DT omits mbox0_init. The 6.12 generic path tries to map that optional
resource and requests IRQs before all receive buffers exist. Stock uses a
three-word platform TX, while the 6.12 v1 header declares four. The J10
v1 configuration disables DRAM messaging, logger and the alive thread.

The CPU_DVFS path shares mailbox 1 between synchronous initialization and
asynchronous notifications. Stock releases the receiver thread only after
INIT. After that point `j10_dvfs_v1_log_count` checks the two byte offsets
in the four-word notification against the 150-entry log at [0x3d0, 0xf88).
Each record occupies 20 bytes. The guard rejects unaligned, out-of-range
and oversized spans above 80 records. Empty spans yield zero. Rejection
says nothing about whether a packet is an ACK. Host tests check all 22500
pairs of record indices and all offsets in a 5 KiB repository. They also
compare command words with the stock enums and check 37249 supply pairs.

The source-only helper `j10_dvfs_v1_decode` in `j10-dvfs-rx.h` expects
prepared tables and stable records already copied into chronological order
across any wrap. It uses the 4.14 `mtk_cpufreq_hybrid.h` bit layout for
LL, L and CCI, computes time-weighted CPU frequencies in whole MHz, then
rounds to available OPPs and applies the last CPU limits. An empty span,
inconsistent record count, non-increasing timestamps, arithmetic overflow
or invalid CPU limits yield an error. Host tests cover 4096 limit and OPP
combinations and 50688 weighted comparisons. This decoder has no IPI
receiver or SRAM access and does not update CPU policies or enable idle
states. Only the transport owner can distinguish notifications from ACKs.

## CPU idle prerequisites

The 6.18.39 prebuilt includes NO_HZ_IDLE, the menu governor and PSCI idle.
With no matching DT idle states, `kernel/sched/idle.c` still calls
`default_idle_call`. The arm64 handler runs WFI. Consequently a driver
reported as `none` does not imply busy polling. The prebuilt KMI exports
`cpuidle_register_governor` but omits `cpuidle_register` and
`psci_cpu_suspend_enter`. A governor cannot supply missing states.

On this board all eight CPUs use PSCI and reference only
`mediatek,idle-state` nodes. The vendor 4.14 cpuidle driver falls back to
WFI until its PM callback is present. The MT6885 LPM code also applies a
2 µs latency constraint before late init. After seeing MCUPM TASK_INIT
it programs PLL and buck control modes, power-control ownership and AP_READY
in mailbox 3. It waits for INIT_FINISH or WAIT and boot time beyond
60 seconds before relaxing the constraint and adding hotplug guards.
The SSPM write in this particular platform path is commented out.
CPU, cluster and MCUSYS states all stop their local timer. A future port
must cover the early gate, timer wakeup, hotplug, suspend and resume before
letting built-in PSCI select those states. The supplied modules leave the
DT and idle configuration unchanged.

## Optional v1 mailbox status driver

`j10-mcupm-v1.ko` is a separate read-only platform driver with no autoload
alias. It can bind the original J10 MCUPM node when no other driver owns
it. It checks all five windows, the four shared control register aliases
and the five interrupt descriptions. Probe reserves the resources. Only
an administrator read of `task_state` on the bound device touches the
mailbox. The driver checks the TOPCKGEN MCUPM mux and the INFRA gate before
and after the single read. It rejects suspended, changing-to-gated and
unknown states. It cannot guarantee continuous clock ownership.

The driver does not enable IRQs, acknowledge firmware messages, send
commands or publish AP_READY. It shares TASK_STA decoding with the older
helper. The helper still requires a separate fully initialized driver named
`mcupm`. Keep this diagnostic owner out of automatic boot and remove it
before using a full transport. Host tests check the DT layout, all relevant
clock field combinations and interrupted reads against the original J10
MCDI slot and state definitions.

## CPU and SRAM voltage monitoring

Load `j10-dvfs.ko` before `j10-dvfsp.ko` in a diagnostic package with the
existing MT6315 / MT6359P bus drivers. The latter binds the J10 DVFSP
node after validating the CPU bin, static tables and four supply paths.
A successful probe registers hwmon and leaves the buses idle. A separate
driver for that node must take over when full hybrid DVFS is ready.

```sh
cat /sys/bus/platform/drivers/j10-dvfsp/*/rails
for dir in /sys/class/hwmon/hwmon*; do
    [ "$(cat "$dir/name")" = j10dvfsp ] || continue
    for i in 0 1 2 3; do
        cat "$dir/in${i}_label" "$dir/in${i}_input"
    done
done
```

Admin-only hwmon voltage inputs use millivolts rounded to the nearest
integer. They return individual VPROC1, VSRAM_PROC1, VPROC2, VSRAM_PROC2
samples, in that order. The platform `rails` attribute takes two sets
with full microvolt precision. It checks the bounds and pair differences,
then formats the three domain readings in the firmware's 10 µV units.
A transiently unavailable provider or unstable sample returns an error.
Each voltage read checks enable and DA status before and after the active
selector, using the existing bus regmap under its owner's device lock.
A suspend prepare callback blocks sampling until resume completion.
No bus map is retained after the read. The module never requests an
enable, a target voltage, an IPI, a policy or a CPU clock change.

The tests compare all four register sequences with the vendor headers,
check 262144 selector inputs and inject read and power failures at each
stage. Build verification checks the two local exports against the newly
built `j10-dvfs` module and all other imports against the prebuilt GKI.
These checks require separate device confirmation of bus ownership, DA
readings, suspend behaviour and the hwmon interface.
