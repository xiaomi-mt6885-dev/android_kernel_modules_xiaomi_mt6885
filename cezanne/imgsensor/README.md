# Cezanne J10 MAIN camera

This bring-up module performs one synchronous identification cycle on the
stock IMX682 Sunny board. It does not stream video or implement the Android
camera HAL. Keep it out of the automatic load list and use a matching
Cezanne kernel with the camera PMIC driver already bound.

## Build and offline checks

Run from the modules repository. Set GKI to override the ACK tree.

    export IMGSENSOR_OUT="$PWD/../out/j10-069/imgsensor078"
    export IMGSENSOR_DTB="$PWD/../out/j10-069/combo079/merged.dtb"
    bash cezanne/imgsensor/build.sh
    python3 -B cezanne/imgsensor/test-dt.py "$IMGSENSOR_DTB" "$IMGSENSOR_OUT"

The build runs the same power, clock and ID sequence on host test doubles,
then checks the module's imported symbols against vendor and GKI CRCs.
The tests cover each single transient fault across eight initial clock
selectors and the live 079 handoff, stuck clock readback, invalid PLL,
busy clock, wrong ID, short I2C transfers, NACKs, timeouts and
reverse-order cleanup. The separate DT
test mutates disposable copies only.

Call imgsensor_dt.prepare_base(dt) before overlay application and
imgsensor_dt.check(merged) afterwards. The base patch matches the MT6359P
driver's ldo-vcamio compatible and claims GPIO145 and GPIO133 through
separate descriptors. The original cam0_rst0/1 and cam0_pnd0/1 states
specify these same pins. GPIO134 remains the FAN53870 reset. The two
original cam0_mclk states select GPIO149 or CMMCLK0 at raw drive code 1
(4 mA on this board).

## Hardware contract

The sensor table in the stock MT6885 camera_hw/imgsensor_cfg_table.c and
the IMX682 Sunny sensor driver establish the power sequence, 24 MHz MCLK,
write address 0x34 and ID registers. imgsensor_cfg_table.h defines AFVDD as
IMGSENSOR_HW_PIN_UNDEF. Leave the focus rails alone. PDN controls the
external supply switch as a GPIO. Use FAN53870 L5 at 1804000 uV, MT6359P
VCAMIO at 1800000 uV and FAN53870 L3 at 2900000 uV, in that order.
The first voltage is the original 1800000 uV request rounded up to the
FAN's 8 mV grid. Reject busy rails, unsupported voltages and failed
readbacks. Shutdown releases only the driver's own enable references.

I2C2 runs at the DT rate of 400 kHz. The driver reserves 0x1a and keeps
the original 0x34 placeholder intact. It holds the bus through reset
release and the two register-address plus byte reads. FAN53870 accesses
on adapter 7 occur outside this critical section. No sensor value,
streaming command, autofocus command or EEPROM write is issued.

The board PMIC clock module does not supply either camera clock. Refuse
an existing camera clock provider. Verify
UNIVPLL is enabled and configured for 2496 MHz before taking the private
CAMTG1 lease. The stock clk-mt6885.c routes UNIVPLL /13 /8 using selector
1. When CAMTG1 is running, accept only the 079 handoff with selector 1,
GPIO149 in CMMCLK0 mode and all three rails idle. This path makes no
clock writes. Disconnect the pad while changing power and restore its
original mode upon a clean shutdown. If CAMTG1 starts gated, only its
CLK_CFG_5 SET/CLR bits and UPDATE bit 22 may be written. Check
the readback and restore the original selector and gate. No PLL writes
or ISP power-domain programming are performed. This checks the digital
clock configuration, not an external measurement of pad frequency.

## Device acceptance

Before inserting j10-imx682.ko, confirm there is no camera user or active
rail and that the FAN driver reported seven registered rails. A successful
probe needs both the hardware ID line containing 0016:0017 = 0682 and the
clock/rail shutdown message. Check regulator state again. A failed
platform_driver_probe can surface as ENODEV at insertion. The precise
phase is printed in the kernel log. Inspect any cleanup failure before
retrying. Remove the successfully loaded module before another cycle.
Sensor recognition alone does not establish CSI, capture, preview,
autofocus, flash or operation of the other camera modules.

### Observed on build 079

A manual load on the J10 found CAMTG1 masked to 0x10000, SCL/SDA at
1/1, RST/PDN/MCLK at 0/0/1 and latch 0. It inherited 24 MHz with
read-only clock registers. The log reported
`MAIN i2c-2@1a reg 0016:0017 = 0682` followed by clock restoration and
all three supplies off. The post-probe check found zero regulator users
and unclaimed pins. The tested j10-imx682.ko SHA-256 was
`c44a3c1e1873f6cd70c32b2e00b9d46f25548ea70f2739984d06df41e86ba17e`.
