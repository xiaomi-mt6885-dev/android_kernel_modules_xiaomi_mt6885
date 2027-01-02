# J10 GPS data link

This directory contains an offline v010 module build and an independent
[optional DT change](../build-v4.md#gps-reserved-memory). Neither one
loads a driver. The v4 packaging option only connects the memory pool.

## Host build

Use the prepared ACK tree from the v4 instructions. GPS_V010 is the
`vendor/mediatek/kernel_modules/connectivity/gps/data_link/plat/v010`
directory in the Xaga 6.12 vendor tree at
`c56c40f5da138514b29eb07aef915aeff27a8594`. CONNINFRA must point to an
external connv2 build containing the headers, conninfra.ko and its own
Module.symvers. Use a fresh output path on a Linux filesystem.

```sh
export GPS_V010=/path/to/gps/data_link/plat/v010
export CONNINFRA=/path/to/compiled/connv2
export GPS_OUT=../out/gps-v010
bash cezanne/gps/build-v010.sh
for cc in gcc clang; do
    CC=$cc bash cezanne/gps/test-v010.sh "$GPS_OUT/v010"
    CC=$cc bash cezanne/gps/test-emi.sh "$GPS_OUT/v010"
done
python3 -B cezanne/gps/test-dt.py "$J10_BASE_DTB" "$J10_OVERLAY_DTBO"
(cd "$GPS_OUT" && sha256sum -c SHA256SUMS)
```

The build checks the provider exports against the binary and verifies
the hash of BUILD.bazel and 115 source and header files. It stages 52
objects from the v010 DDK lists and patches only that copy. The resulting
ko must depend solely on conninfra. The import versions must match both
ACK symbol tables with the same external provider. On J10 ACK 6.18.39
the 106 candidate checks cover 127 imports, including 18 from ConnInfra. Missing vendor prototypes
still generate warnings. BTF was skipped without vmlinux.

## Scope of the patch

The probe requires the J10 dynamic no-map GPS pool, a 1 MiB reservation
within the board's 32-bit allocation window. The v010 layout consumes
404 KiB. The probe checks four register mappings, the seven IRQs and
six LNA pin states. The default pin state belongs to the platform core.
No EMI MPU configuration is programmed by this build.

Initialization requires the pool mapping before setting up links. The
driver requests masked IRQs, tracks successful wake enables, and unwinds
failed requests. It accepts opens only after both data links are ready.
The optional ICAP character device is omitted. The tests extract the
actual patched initialization and IRQ functions and exercise success and
failure with host stubs under UBSan.

## J10 105 boot result

The joint image in ../integrate loaded v010 and bound the GPS platform.
Linux assigned the 1 MiB no-map pool at 0xbfd00000 for this boot. The
driver initialized four 8192-byte buffers and exposed /dev/gpsdl0 and
/dev/gpsdl1. The base is dynamic. Interrupt delivery, full power cycling
and satellite fixes remain unverified.

## J10 106 offline candidate

The driver now checks the single memory-region phandle against the
enabled /reserved-memory/gps-reserve-memory node and validates the
reservation before saving the address. Only the actual pool can supply
DMA start addresses inside the wider hardware remap window. Both the
transfer and wrap addresses must translate before DMA registers are
written. The diagnostic lookup also uses the mapped length.

The 4.14 J10 gps_each_device.c ioctl list ends at 20. The stock
gps_dl_linux_plat_drv.c writes GPS state to status_dummy_cr for modem
blanking. This register provides no documented reverse status path.
The port keeps that write and returns the legacy unsupported-command
error (-EFAULT) for ioctl 21. The host DT checks reject an invented
b13b14-status-addr. No modem status source was added.

The separate ConnInfra message about a missing lowercase GPS node may
still appear. That provider looks for LK emi-addr and emi-size properties.
Its MT6885 remap implementation ignores the GPS base argument. This
GPS module obtains its pool independently through reserved memory.

test-emi.sh uses the built source and host stubs to exercise pool
selection, rejected reservations, three possible bases, four DMA
channels, failed translations with no MMIO writes, and ioctl 21.
test-dt.py takes a J10 base DTB plus its overlay, checks the merged
resources and rejects 23 malformed trees. These are host tests only.
