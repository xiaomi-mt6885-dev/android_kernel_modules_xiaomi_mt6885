# Cezanne GM30 recovery v3

This is a standalone KernelSU ZIP for the opted-in J10 6.18 battery
driver. It keeps the v2 module ID, so installing it updates the existing
module. The v2 sources and archive remain available for comparison.

Both hooks wait up to 180 seconds for boot completion and then poll every
two seconds for up to 120 seconds for the record and power supply nodes.
Each poll honors disable, removal, safe mode and loss of boot readiness.
The vendor device property takes priority over the generic product name.
An existing nonnegative battery cycle count, including 0 or 512, ends
the attempt without opening the record. Only ENODATA from the kernel
permits an import. Missing files and transient errors before the write
can be retried. Invalid data and permission failures stop the attempt.

The helper holds an exclusive advisory lock on its module directory
through the check, import and readback. Another concurrent invocation
exits while the owner is active. The kernel releases the lock on exit.
Each invocation can submit at most one write. A later invocation first
checks the current cycle count. The gauge's own one-shot guard also
covers unrelated writers and persistent ENODATA after an invalidation.

The helper uses the unmodified ../../gm30-restore.h for a validated
read-only snapshot of old_fg_data and for the independently validated
import into mtk-gauge/gm30_restore. It reads battery/cycle_count up to
six times over five seconds after a successful write or EALREADY.
Verification requires the exact saved count. A changed record or a cycle
boundary during the check can produce a mismatch. A mismatch is logged
and never causes the helper to rewrite the record or retry that write.
No charging parameters, persistent properties or SELinux rules change.

## Host checks

Run in this directory with a fresh output file and the ARM64 static GCC
toolchain used by v2.

~~~sh
bash test.sh
python3 -B build.py "$OUT/cezanne_gm30-v3.zip"
python3 -B build.py --verify "$OUT/cezanne_gm30-v3.zip"
~~~

The host tests use GCC and Clang with UBSan, simulated record and gauge
descriptors, a real directory lock, and shell mocks for both hooks. They
exercise delayed registration, a 48-second mount delay, duplicate calls,
timeouts, invalid data, readback errors and ZIP verification. The v3 ZIP
has not been installed or tested on a phone. A successful host run cannot
establish that the ROM invokes either hook or grants access to the nodes.
