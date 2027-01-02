# Redmi K30 Ultra (cezanne, MT6885) ACK 6.18 bring-up

For the current dual-image layout, see the [v4 build instructions](build-v4.md)
and [J10 partition and boot flow notes in Chinese](vendor-boot-v4.zh-CN.md).
The early test007 notes below describe the original single-image v2 layout.

The early builds used `bash cezanne/build.sh` in the modules checkout. Set GKI to a prepared
6.18.39-android17-6-g17b650a4e41b-ab17093686-4k tree containing common,
out, dl/Image.gz and toolchain/clang-r596125. Requires dtc tools, Python 3
and aarch64-linux-gnu-gcc with static libc.

BACKUPS (default ../backups) must contain official.img (MIUI V14.0.5.0
SJNCNXM boot v2), dtbo.img from the device and fstab.emmc, fstab.mt6885,
fstab.mt6889 copied from its running /vendor/etc. These files are ROM
specific. The early ../out/test007.img kept the original Android init
and supplied mount flags including formattable. Back up user data first.

Early PID 1 loads the watchdog, clock gates, UFS, PHY and MTU3 before
handing off to Android. Diagnostic kernel snapshots use bytes [8,12) MiB
of the 40 MiB expdb partition only if blank or already marked. Keep logs
private. The early v2 builds used only the boot partition.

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

## GPU bring-up (test015–017)

This supersedes the manual DRM steps above. Build with graphics.sh then
build.sh. The boot loader leaves MFG off. cez-mfg holds the two verified
750 mV rails, selects clk26m, starts MFG0/1, releases bus protection and
uses the shader-present bitmap to start MFG2–6. This is a bring-up mode,
not runtime PM or DVFS. Do not suspend or use as a daily kernel.
On failure the ready flag remains false; reset before retrying.

Test015 expdb confirmed GPU ID 0x90800011, shader mask 0x660067 and
both DRM nodes. Test016 checks /sys/module/cez_mfg/parameters/ready
before inserting Kbase. GPU IRQ and /dev/mali0 worked, but Android's
first open after switch_root could not load valhall-1691526.wa.
Test017 uses the existing 440-byte boot firmware (byte-identical to
the Cezanne 4.14 firmware) and retains it at Kbase probe.

## Graphics and system startup (test018–022)

test018 fixed the CPIO directory order and confirmed that Kbase retained
the 440-byte WA firmware. test019 added the MTK DMA heaps. test020 uses
the GED gralloc-extra bridge only, with DVFS disabled. test021 added
I2C7 and I2C9 with their original channel offsets and AW2015 LEDs.
Both chips reported 0x31, all six LED class devices appeared, and the
boot animation was visible on the panel. SurfaceFlinger stayed alive but
PersistentDataBlockService timed out because Android 17's ueventd rules
require /dev/block/platform/bootdevice/by-name instead of 11270000.ufshci.
test022 restores this legacy host name before the UFS driver binds.
The official DTBO and the running ROM's fstab are unchanged.

### Verified test022 checkpoint

Stock DTBO SHA256 8594f92a3ed36f6ba21516f04a4e6ca84f6d2f1e2b3fb7e425ff4d24860c3c83.
Boot v2 SHA256 8d2faeda8da7da8c84440db2f71c4cf93845636b10091bea6c81f0bb22ec42fe.
On Cezanne Android 17, the stock ueventd path resolved, system_server
passed phase 500, sys.boot_completed reached 1, bootanim stopped and the
launcher started. The panel was visually confirmed and screencap produced
1080x2400. Authenticated adb root worked with SELinux enforcing.
This is a development image. No input devices yet, battery absent in
Android, no verified charging, suspend or DVFS. GPU runs at 26 MHz.
Kbase still warns about hrtimer setup at probe.

### test023 watchdog handoff

test022 restarted with boot reason Watchdog after the 135 s console mark.
The ROM has no observed watchdog takeover. Use watchdog.open_timeout=0
to keep the kernel servicing the running hardware watchdog until userspace
opens it. The GKI Image and ramdisk contents match test022.
The same boot ID survived 185 seconds with sys.boot_completed=1.
This does not mean Android services were stable: composer@2.3 crashed
in DrmModeCrtc::setReqSize during virtual display creation. SurfaceFlinger
and system_server restarted and the lock screen returned. Bluetooth HCI
initialization also failed. Input and battery support remain outstanding.
Boot SHA256 41c7caa046a4cba1f6883ae4ad9d4a1db041aaf5cec2f56e2a403fac6836c266.

### test027 — J10 touch and virtual displays

Extract the two J10 files from the Cezanne 4.14 source before building
(run from the modules checkout, with the original tree at ../stock):

```sh
for part in cfg fw; do
  name=goodix_gt9896_${part}_J10.bin
  objcopy -I ihex -O binary "../stock/firmware/$name.ihex" "../backups/$name"
done
```

pack.py checks both SHA-256 digests and installs them into /lib/firmware
in the boot ramdisk. The legacy DT version strings also occur on GT9886
devices. Use the J10 Yellowstone register table (PID 0x4022, event 0x4180).
The driver compares versions without rewriting controller flash.
I2C5 uses 400 kHz open drain for MT6360. Only LDO2 is registered here.

Enable DP_INTF for the three-CRTC layout expected by the MT6885 composer.
Keep the DP transmitter disabled and select the vendor blit path for virtual
displays. Check physical composition and screen recording separately.

### test041 — MT6359P gauge and MT6360 ADC

The stock root-level gauge lacks the MFD parent and named IRQ resources.
Keep that node disabled and bind a child under the PWRAP PMIC. Reference
the existing Cezanne /battery profile for the in-kernel gauge. The MT6359P
ADC supplies BAT_TEMP, BATADC, VBIF, IMP and IMIX_R. VSYS is channel 3 of
the separate MT6360 ADC, which needs kfifo_buf and industrialio-triggered-buffer
from the ACK helpers before probe.

power.sh runs the vendor build before stripping the battery module. The
packer checks the merged phandles, module order and the extracted battery
module against the staged binary. For runtime checks compare the battery
uevent, mtk-gauge/bat_vol_get and dumpsys battery. Charging status alone
does not establish positive net battery current or SOC calibration.

### test043 — ACK timer callbacks

Pass callbacks directly to hrtimer_setup for battery polling and Mali JM
timers, including vinstr and the stack-based GPU reset timeout. Assigning
the callback after setup triggers the ACK null-function warning.

### test047 — AW8697 haptics

Keep the original Cezanne DTBO. The driver matches awinic,aw8697_haptic
and uses J10 pinctrl states and vib_* parameters. Copy aw8697_haptic.bin
and aw8697_rtp_1.bin from /vendor/firmware on the target to ../backups
before building. The packer checks both digests. Load the RAM waveform
during probe while first-stage /lib/firmware is available.
