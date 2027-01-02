# Cezanne MAIN descriptor tests

Run `bash modules/cezanne/camera-hal/next/build.sh` from the Cezanne root.
The script builds and tests in `out/j10-069/all106/camera-next`. It reads
the original 106 MAIN metadata to check that existing descriptors match.
It leaves the existing image, modules, manifests and test clients unchanged.

The alternate `ko/j10-camera-idle.ko` keeps the existing module name and
private `/dev/j10-kd-camera` ABI. It is a replacement for an isolated
test build. It cannot run alongside the original MAIN module. The static
`j10-camera-next-check` client targets this alternate module and issues
SET_DRIVER, which can power the sensor once on actual hardware. The build
runs host tests only. No Android device or camera service is contacted.

The host generator runs selected read-only cases directly from the pinned
4.14 IMX682 Sunny driver using DPHY_2LANE=0. Only constant results are
included in the module. The v1_1 userspace bridge determines their layout.

| Feature ID | Result |
| --- | --- |
| 3082 | VC_INFO through the pointer in slot 1, 60 bytes |
| 3086 | PDAF_INFO through the pointer in slot 1, 460 bytes |
| 3089 | PDAF capacity in slot 1 |
| 3128 | Exposure start offset in slot 1 |
| 3131 | Scenario in slot 1, four-byte binning result and length |
| 3137 | Frame sync flag and shutter margin in slots 1 and 2 |
| 3138 | AWB request in slot 1 |

Scenarios 0, 1, 2, 4 and 5 share the stock PDAF and VC descriptors.
For 3, 6, 7 and 8, the original bridge zeroes both structures and the
sensor leaves them untouched. The stock VC0 dimensions are 4000 by 3000
even where the preview crop is 4624 by 3472. They are preserved here
for ABI comparison. Do not use this descriptor as verified CSI geometry.

The checker covers these nine scenarios, exact destination boundaries,
the binning length change, negative cases and the original MAIN queries.
This work does not implement sensor streaming, publish provider nodes or
establish Android camera enumeration.
