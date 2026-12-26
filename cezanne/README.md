# Redmi K30 Ultra (cezanne, MT6885) ACK 6.18 bring-up

Run bash cezanne/build.sh in the modules checkout. Set GKI to a prepared
6.18.39-android17-6-g17b650a4e41b-ab17093686-4k tree containing common,
out, dl/Image.gz and toolchain/clang-r596125. Requires dtc tools, Python 3
and aarch64-linux-gnu-gcc with static libc.

BACKUPS (default ../backups) must contain official.img (MIUI V14.0.5.0
SJNCNXM boot v2), dtbo.img from the device and fstab.emmc, fstab.mt6885,
fstab.mt6889 copied from its running /vendor/etc. These files are ROM
specific. The output ../out/test007.img keeps the original Android init
and supplied mount flags including formattable. Back up user data first.

Early PID 1 loads the watchdog, clock gates, UFS, PHY and MTU3 before
handing off to Android. Diagnostic kernel snapshots use bytes [8,12) MiB
of the 40 MiB expdb partition only if blank or already marked. Keep logs
private. No vendor_boot partition is needed.

Extract a local log with `python3 cezanne/read_log.py expdb.img > boot.log`.
The diagnostic build sets watchdog.open_timeout=150. This does not select recovery.

test002 reached Android second stage but Beanpod Keymaster aborted repeatedly.
test003 stages the MTK RPMB core before UFS, then loads Microtrust 400 after
storage discovery. The legacy RPMB interface rejects key provisioning.
Device registration and Android boot need separate runtime validation.

test004 restores TEE_IOC_SHM_ALLOC. On the M2006J10C test device, adb shell
became available, /data mounted and /dev/rpmb0, /dev/isee_tee0 and
/dev/ut_keymaster existed. Beanpod Keymaster, teei_daemon and keystore2
were running. HWC and SurfaceFlinger restarted without DRM or Mali.
Android boot completion and secure storage transactions remain unverified.
Boot SHA256 87c11ac8676e26e7242b16dcf1ad34ab062ba438a80fddca2410621b7cdbc3e3.

## Graphics diagnostics (test012)

Use the matching Android 17 plat_sepolicy.cil from the test ROM in BACKUPS
(SHA256 checked). The debug ramdisk uses the unmodified policy and keeps
ADB authentication enabled. Run adb root from an authorized host.
Run bash cezanne/graphics.sh before bash cezanne/build.sh. In addition to
the GKI paths above, this development build uses the Cannon out-vendor
Kbuild config and modules/gki-ko/ack-helpers build outputs. Only the
modules in graphics.load are added to the boot ramdisk for graphics.
MT6885 Mali is built but its device remains disabled pending power support.
The clock providers retain LK clocks and do not implement runtime power
management. The J10 panel currently targets only 60 Hz command mode.

For fault isolation the ramdisk does not autoload mtk_iommu or mediatek-drm.
After adb root, push the matching out/ko/{mtk_iommu,mediatek-drm}.ko
to /data/local/tmp and insmod them in that order while recording dmesg.
On test011 this registered card0 and DSI-1 (1080x2400) but the first
commit stalled on STREAM_EOF and M4U reported read faults. Registration
alone does not establish panel output. SurfaceFlinger cannot start without
a working EGL implementation. Keep a boot backup available for recovery.

test012: both manual insertions succeeded with SELinux enforcing. DSI-1
was connected and enabled, RDMA0 received interrupts and no repeat of
the two read faults or STREAM_EOF timeout was observed during sampling.
SurfaceFlinger still aborts with "no suitable EGLConfig found". No boot
completion or visible frame confirmed. Boot SHA256
e45448e4e91a657f046a47c4193b5b68e75c0c79228148b3624b5a1c3e38fd33.

## MT6885 GPU supplies (test013–014)

Run graphics.sh first, then build.sh (includes power.sh). Keep the matching
vendor output from graphics.sh. For test014 the PMIC clocks, PMIF, SPMI
PMIC, MT6315, PWRAP, MT6397 and MT6359P regulator modules load before DRM.
No voltage targets or GPU power transitions are requested by the diagnostic.
The MT6885 4.14 APIRQ block is referenced via mediatek,eint; its 223 lines
use legacy numbering. PMIF and SPMI master offsets match the MT6873 tables
for all 45 and 12 entries respectively. Test013 live insertion found chip
ID 0x15 on slaves 3, 6 and 7, and both supplies measured 750000 uV.
The optional out/ko/mfg-state.ko reads only the always-on SPM registers.
On test012 all MFG0..6 controls read 0x1112 (off). Do not access GPU MMIO
until rails, domains, isolation and clocks are verified.

test014 cold module registration: both 7_vbuck1 and vsram_others had
the correct of_node links and were enabled at 750 mV. DSI-1 remained
connected/enabled after manual DRM load. SurfaceFlinger still restarts.
Boot SHA256 abbac4050e2f34a6e44e0112d9b9132a6eced867d0e0a87fefb3b1709e4e7d8e.
