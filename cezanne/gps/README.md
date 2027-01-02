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
CC=gcc bash cezanne/gps/test-v010.sh "$GPS_OUT/v010"
CC=clang bash cezanne/gps/test-v010.sh "$GPS_OUT/v010"
(cd "$GPS_OUT" && sha256sum -c SHA256SUMS)
```

The build checks the provider exports against the binary and verifies
the hash of BUILD.bazel and 115 source and header files. It stages 52
objects from the v010 DDK lists and patches only that copy. The resulting
ko must depend solely on conninfra. The import versions must match both
ACK symbol tables with the same external provider. On J10 ACK 6.18.39
the checks covered 125 imports, including 18 from ConnInfra. Two clean
builds produced identical stripped modules. Missing vendor prototypes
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

The phone on 4.14 exposes gpsdl0 and gpsdl1. The 6.18 module still needs
a working ConnInfra provider and verified runtime memory access. Binding,
interrupt delivery, power sequencing and satellite fixes remain untested.

## J10 105 boot result

The joint image in ../integrate loaded v010 and bound the GPS platform. The final boot assigned 1 MiB at 0xbfd00000, initialized four DMA buffers and exposed /dev/gpsdl0 and /dev/gpsdl1. This is a dynamic reservation. Do not hardcode this address. ConnInfra still attempts a different lowercase GPS path with emi-addr and emi-size. The B13/B14 modem status query lacks b13b14-status-addr. No position fix or modem status query has been verified.
