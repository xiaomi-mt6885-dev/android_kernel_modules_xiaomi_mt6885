# Cezanne MD6297 host tests

Run these checks on Linux or WSL with Python 3.9 or later, a host C compiler
and its UBSan runtime. The optional device tree check also uses `fdtget`
from device-tree-compiler.

Run all five C tests from the modules checkout.

```sh
python3 -B cezanne/modem-test/check.py
```

Pass a merged board DTB with the modem nodes enabled to include the device
tree check. The following command keeps the generated C files and binaries
in a fresh directory for inspection.

```sh
work=$(mktemp -d)
python3 -B cezanne/modem-test/check.py --dtb /path/to/merged.dtb --out "$work"
```

The scripts locate the drivers relative to this directory. Input and output
paths resolve from the caller's working directory. Without `--out` each test
creates and removes its own temporary directory. Set `TMPDIR` to choose
its parent. Use `--cc` or `HOSTCC` to select the host compiler executable.

The tests compile selected functions from this checkout with host substitutes
for kernel services. The C templates include a J10 LK v3 fixture containing
only the memory layout. A kernel build, boot images and device logs are
unnecessary.

- `check.py` verifies shared memory sizes, offsets, overlap and four malformed
  layouts. With `--dtb` it also checks MD1, the power provider and the ten
  named CCIF and DPMAIF clocks.
- The slots test in `check.py` checks the five MD flags read by J10
  `ccci_mdinit`, the byte count and the original output on other boards.
- `check-power.py` exercises LK power retention, register write order and
  four timeout paths with a mock regmap. It also checks that MD1 restart
  reapplies the four LK voltage requests after simulated firmware changes,
  preserves the MT6885 order and propagates failures.
- `check-start.py` exercises first boot, restart, missing interfaces, clock
  rollback, CCIF ring capacities, the unmapped CONSYS exception, start and
  stop errors and the generic start path.

The last two scripts can also run independently. All scripts exit nonzero
on failure. Source extraction uses the driver declarations as anchors.
Update those anchors alongside any signature or layout changes.

These checks do not load drivers or contact a phone. On-device validation
must cover interrupts, HS1 and HS2, the reported baseband version and
network registration separately.

## J10 v4 boot test

Build with `MD_OUT=../out/md070 bash cezanne/modem.sh` and pass
`--modem ../out/md070/ko` to pack.py. The load list selects eight modules.
The standalone LK diagnostic is excluded.

On J10 with build 070, init loaded the modules without an adb start command.
MD1 passed BROM and reached states 2, 3, 4 in about 1.1 seconds. The reported
firmware was MOLY.NR15.R3.TC8.PR5.SP.V4.P50. A single SIM registered on
NR SA. In one outgoing call the foreground state advanced through dialing,
alerting and active on LTE, then returned to idle and NR SA. Call audio,
dual SIM, sustained throughput and modem crash recovery need separate tests.
