# Cezanne reboot-to-bootloader notifier

`j10-reboot.ko` restores the J10 RTC request for the exact kernel restart
command `bootloader`. Load it after the matching MT6359P RTC driver
has bound. Loading checks the device, vendor driver, resource and regmap
identity without reading or writing hardware. Unloading unregisters the
blocking notifier. There is no userspace write API.

The notifier runs before device shutdown and leaves reset to the existing
watchdog and firmware. Under the bound RTC driver's mutex, it checks for a
busy RTC, sets only PDN1 bit 13, triggers WRTGR, waits at most 500 ms for
CBUSY and checks the flag by readback. A busy owner, error or timeout is
logged and the regular reboot chain continues. No other reboot reason
touches the RTC. A verified flag does not establish that firmware honored
the request. Confirm actual fastboot enumeration separately.

## Source evidence

* The original device's `backups/config.gz` selects `MTK_WATCHDOG`,
  `MTK_WATCHDOG_COMMON_V2`, `RTC_DRV_MT6358` and `MT6358_MISC`. In
  `stock/drivers/watchdog/mediatek/wdk/wd_api.c`, `arch_reset` calls
  `rtc_mark_fast` for this command. The alternative
  `drivers/watchdog/mtk_wdt.c` path requires `MEDIATEK_WATCHDOG`, which
  this build does not select.
* In `stock/drivers/mfd/mt6358-misc.c`, the MT6359P misc node uses a
  DSN base of 0x580. BBPU, PDN1 and WRTGR are 0x588, 0x5b4 and 0x5c2.
  The current `mt6397-core.c` MFD resource starts at BBPU. The vendor
  `mt6397/rtc.h` offsets from that resource resolve to the same registers.
* `cannon/ack618/io/mtk_wdt.c` resets without using the command. The
  current `rtc-mt6397.c` does not expose a fast boot nvmem cell. This
  companion uses the same in-tree vendor RTC header and build configuration
  as `cezanne/rtc.sh`. Recheck its private struct layout and ownership before
  using with any other RTC build.

## V4 integration

The v4 build stages the notifier and passes `--reboot` to the final pack.
To stage it independently after `cezanne/build.sh`, run
`bash cezanne/reboot/stage.sh` with the same exported `OUT` and `GKI`.
The step checks the RTC and MFD source copies, vendor headers, merged DTB,
module names and vermagic. It builds in `$OUT/reboot`, runs the host tests
and installs the checked module at `$OUT/ko/j10-reboot.ko`. The final pack
must select the notifier and load it directly after `rtc-mt6397`. Staging
alone does not change the ramdisk.

The stage requires a host C compiler with UBSan, kmod, fdtget and the
prepared GKI files `dl/kernel_aarch64_Module.symvers` and
`out-vendor/abi_symbollist.raw`. It uses `test.sh --target-only` to
verify the generated DTB without requiring a live phone dump. The standalone
test additionally checks the original `config.gz` and `live.dtb` from
`BACKUPS` (default `../backups`).

## Device verification

With the J10 test076 RTC and the notifier loaded, `adb reboot bootloader`
recorded the verified RTC flag in pstore. Fastboot reported product
`cezanne` and vendor_boot size 0x4000000. A subsequent fastboot reboot
returned to Android normally.

## Offline verification

Run from the modules checkout.

```sh
bash cezanne/reboot/test.sh ../out/j10-069/combo074/merged.dtb
CC=clang bash cezanne/reboot/test.sh ../out/j10-069/combo074/merged.dtb
bash cezanne/reboot/build.sh
```

The default output directory is `../out/j10-069/reboot076`. Set `REBOOT_OUT`
to override it. The build copies the prepared vendor kernel output into
that directory, checks imports and GKI symbol CRCs, and emits a SHA256
manifest. The UBSan test harness exercises the real notifier with a mock
RTC, checks command filtering and resource guards, injects bus errors,
timeouts and readback mismatches, and verifies all 65,536 initial PDN1
values. No device operation is performed.
