#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../../.."
g=$(realpath "${GKI_ROOT:-$HOME/cannon/gki-6.18.39}")
o=$(realpath -m "${J10_SLEEP_OUT:-../out/j10-069/all106/pm}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"
mkdir -p "$o/build" "$o/gki"
export TMPDIR="$o/build"
cp -a "$g/out/." "$o/gki/"
cp cezanne/pm/sleep/j10-sleep.c "$o/build/"
echo 'obj-m += j10-sleep.o' > "$o/build/Kbuild"
make -s -j2 -C "$g/common" O="$o/gki" M="$o/build" ARCH=arm64 LLVM=1 W=1 modules
cd "$o"
ko=j10-sleep.ko
llvm-strip --strip-debug -o "$ko" "build/$ko"
llvm-nm -u "$ko" | awk '{print $NF}' | LC_ALL=C sort > imports
diff -u - imports <<'IMPORTS'
__stack_chk_fail
__tracepoint_suspend_resume
_raw_spin_lock_irqsave
_raw_spin_unlock_irqrestore
ktime_get
ktime_mono_to_any
memcpy
of_machine_compatible_match
register_pm_notifier
strcmp
synchronize_rcu
synchronize_rcu_tasks_trace
sysfs_emit
sysfs_emit_at
tracepoint_probe_register
tracepoint_probe_unregister
unregister_pm_notifier
IMPORTS
if grep -Fvx -f "$o/gki/abi_symbollist.raw" imports; then exit 1; fi
test -z "$(modinfo -F alias "$ko")$(modinfo -F depends "$ko")"
test ! -s build/Module.symvers
llvm-objdump -d "$ko" > j10-sleep.asm
if grep -E '[[:space:]](smc|hvc)[[:space:]]' j10-sleep.asm; then exit 1; fi
modprobe --dump-modversions "$ko" | awk '
    NR==FNR {crc[$2]=$1; next}
    {n++}
    crc[$2]!=$1 {print "CRC error", $2, $1, crc[$2]; failed=1}
    END {print n, "symbols checked"; exit failed || !n}' "$g/dl/kernel_aarch64_Module.symvers" -
modinfo -F vermagic "$ko"
sha256sum "$ko" > SHA256SUMS
sha256sum -c SHA256SUMS
