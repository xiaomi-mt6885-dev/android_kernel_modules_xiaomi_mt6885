# Cezanne media heap permissions v3

Standalone KernelSU candidate for J10, ACK 6.18 Android 17. It keeps the
module ID `cezanne_media_heaps` for upgrades. The v2 files in the parent
directory still match the archived 105 ZIP. Neither ZIP was installed
during this host test.

## Why run a third hook?

In `out/j10-069/all105/device/after.txt` both mtk_mm nodes were
`0600 root:root` at uptime 72.41 s. The older script on the phone restored
`0440 system:camera` when started manually. The 105 `device/boot.log`
records heap creation at 1.804 s, coldboot at 18.976 s, KernelSU
post-fs-data at 26.548 s, media.swcodec at 29.506 s, KernelSU services at
29.597 s and KernelSU boot-completed at 54.615 s. This leaves a gap
between the early and late hooks. The reason for the missed permissions
on that boot is still unknown.

- `post-fs-data.sh` tries once without a sleep. It is the only hook that
  preceded media.swcodec in the 105 log.
- `service.sh` checks again, with up to six attempts one second apart if
  nodes or sysfs entries are missing or another invocation holds the lock.
- `boot-completed.sh` checks once more. No daemon runs after the hooks.

## Scope and failure handling

Every attempt checks module disable and removal markers, safe mode,
vendor device, release and SELinux Enforcing. No SELinux policy, init
service or system heap changes are included. The static ARM64 helper
takes a nonblocking lock on its executable, pins only `mtk_mm` and
`mtk_mm-uncached` with O_PATH and rejects symlinks and non-character
devices. Both nodes must have the expected dmabuf_system_heap_device
label and match their respective sysfs device numbers, with one major
and distinct minors.

Only `0600 root:root` and `0440 system:camera` are accepted initially.
An already-correct node is left alone. For each remaining node, remove
write access first, set UID 1000 and GID 1006, then grant group read.
Recheck the pinned inode, path, label, owner and mode at each step. On
failure undo this invocation's changes in reverse order while the
identity and permissions still match. If another actor replaced or
relabeled the node, rollback stops on that node. Unexpected intermediate
permissions are left for inspection. Disabling the module and rebooting
returns permission handling to the ROM.

The hooks log their final helper result under `cezanne_media_heaps`
when Android logging is available. A gate that prevents running the
helper also skips this log.

| rc | Meaning |
| --- | --- |
| 0 | Both nodes verified at the target permissions |
| 1 | Lock, change or verification error, check for partial rollback |
| 2 | Refused node identity, state or access during initial checks |
| 75 | Node or sysfs entry missing, or lock busy |

## Host checks

From this directory with GCC, Clang, aarch64-linux-gnu-gcc and Python 3,
choose a new output path for the build. Verification leaves the file intact.

    bash test.sh
    python3 build.py /tmp/cezanne_media_heaps-v3.zip
    python3 build.py --verify /tmp/cezanne_media_heaps-v3.zip

The C harness mocks filesystem operations. It exercises both mixed states,
repeated invocation, unavailable peers, unexpected types, IDs, labels,
device numbers, replacement and relabeling, explicit and silent failures
at each write, and rollback. The shell tests use temporary files and
mock commands to test each hook and retry limit. Verification compares the
entire ZIP with a fresh build, including modes, order and payloads.

## Pending hardware checks

On a future authorized test, check hook results, SELinux denials and both
nodes before unlock and after boot. Confirm that the two system heaps
retain their original permissions. Verify moving frames during recording
and decoding. Host tests do not establish access to SELinux xattrs or
procfs file descriptors under Android, successful boot recovery, or codec
function.
