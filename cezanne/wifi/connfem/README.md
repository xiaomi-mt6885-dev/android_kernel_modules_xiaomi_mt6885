# Cezanne ConnFEM registration test

Run `bash cezanne/wifi/connfem/build.sh` from the modules tree. It extracts
ConnFEM from the pinned Xaga commit in `$HOME/xaga/xaga-6.12-kernel` and
builds one external module against `$HOME/cannon/gki-6.18.39/out-vendor`.
Override the roots with `XAGA` and `GKI`. The script checks both GKI symbol
tables and runs the host tests before copying the stripped module,
`Module.symvers` and `SHA256SUMS` to `../out/j10-069/bringup090/connfem`
or `CONNFEM_OUT`. It leaves the staged source in the printed build directory.
Use `bash cezanne/wifi/connfem/test.sh <build-directory>` to repeat the
sanitizer tests. Set `CC` to choose the host compiler.

The standalone patch applies directly to Xaga. Neither build changes the
boot load list.
The character device gets its operations and module reference before the
device event. Registration errors preserve their errno and unwind the
driver, device number, class and cdev in reverse order. A configuration
context can exist without a matching platform device, so the final cleanup
also handles contexts left after unregister. Host tests exercise failure
at each of five stages with no configuration, a file-backed context and a
bound device, plus normal unloads and a matching DT.

## Full Wi-Fi build

After applying the MT6885 changes to a disposable Wi-Fi source tree, run
`bash cezanne/wifi/connfem/stage.sh "$WIFI_OUT/connfem"` before compiling
ConnFEM. This replaces only the staged connfem_module.c using the pinned
source and the same rollback patch. It verifies the ConnFEM API header
and enables firmware processing by default. Repeat the host tests with
`bash cezanne/wifi/connfem/test.sh "$WIFI_OUT/connfem" firmware`.

The standalone and integrated builds check their respective defaults before
running the same error paths. Only the standalone registration mode has
been exercised on the phone.

## On-device scope

Only test an idle Cezanne running the matching 6.18.39 ACK build. Check the
device and release, verify the checksum and confirm that no radio driver
owns the endpoints. Leave conninfra, emimpu, wmt_chrdev_wifi,
wlan_drv_gen4m and bt_drv_6885 unloaded. Check for an existing connfem
module, platform driver, device and class before testing. The supplied
module defaults to `registration_only=1`. This skips both firmware requests,
rejects a matching DT node before driver registration and blocks platform
probe. Keep that setting during this test.

Insert only `connfem.ko` with `registration_only=1`. Check for `Y` in
`/sys/module/connfem/parameters/registration_only`, the unbound
`/sys/bus/platform/drivers/mtk_connfem` directory and a matching device
number in `/sys/class/connfem/connfem/dev` and `/dev/connfem`. Leave the
character device unopened. With no references, unload using
`rmmod connfem` and check that all four entries disappear. A successful
round trip only validates registration and cleanup. FEM data, EMI policy,
radio power, Wi-Fi and Bluetooth still require separate testing.

On J10 build 089 (6.18.39, Enforcing), two consecutive standalone loads
created an unbound platform driver and matching 484:0 nodes. Both unloads
removed the module, class, driver and device. The original vendor module
still fails its kernel module size check at boot.
