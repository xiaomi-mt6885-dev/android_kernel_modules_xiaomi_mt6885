# Redmi K30 Ultra (cezanne, MT6885) ACK 6.18 bring-up

Run bash cezanne/build.sh in the modules checkout. Set GKI to a prepared
6.18.39-android17-6-g17b650a4e41b-ab17093686-4k tree containing common,
out, dl/Image.gz and toolchain/clang-r596125. Requires dtc tools, Python 3
and aarch64-linux-gnu-gcc with static libc.

BACKUPS (default ../backups) must contain official.img (MIUI V14.0.5.0
SJNCNXM boot v2), dtbo.img from the device and fstab.emmc, fstab.mt6885,
fstab.mt6889 copied from its running /vendor/etc. These files are ROM
specific. The output ../out/test004.img keeps the original Android init
and supplied mount flags including formattable. Back up user data first.

Early PID 1 loads the watchdog, clock gates, UFS, PHY and MTU3 before
handing off to Android. Diagnostic kernel snapshots use bytes [8,12) MiB
of the 40 MiB expdb partition only if blank or already marked. Keep logs
private. No vendor_boot, display stack, root daemon or boot guarantee.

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
