# Cezanne SIM tray switch

The stock `cezanne_user_defconfig` selects CONFIG_SIMTRAY_STATUS. Its
`drivers/misc/simtray.c` exposes the raw switch input as a read-only
`status` attribute. The 105 LK snapshot shows the `odm:simtray` platform
device and its DT link without a driver. The same DT is sufficient for
this module.

GPIO43 doubles as the SIM1 hot-plug input. Stock `cezanne.dws` selects
INT_SIM1_MODE1 and a pulled-up input. The 105 boot log names the same
line as GPIO_SIM1_HOT_PLUG. Requesting it as a GPIO could change its
multiplexer. The driver holds a reference to the GPIO device, resolves
the controller-relative descriptor and reads the direction and raw input
only. It has no GPIO claim, pinctrl state, IRQ or modem interaction.
Output direction causes an error at probe or on a subsequent read.

From this directory run `bash test.sh [merged.dtb]` and `bash build.sh`.
The tests compare the DWS file and stock source with the supplied DT,
exercise invalid inputs and check raw values under GCC and Clang UBSan.
The build checks Android 17 imports, CRCs and the GPIO symbol allowlist.
The default output is `out/j10-069/all106/simtray/ko/j10-simtray.ko`.
Set SIMTRAY_OUT to override the output root for both scripts.

Load after the MT6885 pin controller. Check the driver link resolves to
`simtray-status` and read `/sys/bus/platform/devices/odm:simtray/status`.
It should be mode 0444 with one raw 0 or 1 followed by a newline. Verify
a transition with physical tray movement and verify normal hot-plug
operation before labeling the polarity. The offline checks do not
establish a successful probe or a physical transition.
