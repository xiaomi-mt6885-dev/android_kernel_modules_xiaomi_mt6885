# Cezanne MT6885 SENINF receiver bench

From this directory run ./build.sh. It builds a private j10-sen-rx.ko
and static arm64 j10-sen-rx-check in out/j10-069/all106/seninf. The script
checks the original sources before and after staging, builds with J10_IDLE,
and never touches the stock HAL, existing modules, DTB or load list.

## What the receiver captures

The private /dev/j10-sen-rx node keeps the existing privileged single-open
transaction, clock checks, CAM and SENINF resource ownership and verified
shutdown. Loading the module alone does not transition CAM power. Opening it
cycles CAM and applies the existing 13 MUX disables. Keep other camera and
clock-meter users idle during a future bench test.

The staged kernel mapping spans the eight checked digital resources from
0x1a004000 through 0x1a00bfff. The first SMI subcommon starts at 0x1a00c000.
The base user mapping remains a read-only snapshot of the original MUX page.
There is no raw MMIO or PHY access from userspace.

A private J10_RX_PAIR read returns 656 bytes acquired during open. Two samples
are separated by 5 to 5.5 ms of requested sleep. Both require ready power,
bus protection released, SENINF and LARB gates open and the same idle MUX.
Each contains the global control, status and eleven check results plus eight
words for each of eight receiver channels. The register addresses come from
stock drivers/misc/mediatek/imgsensor/src/common/v1_1/seninf.c and MT6885
seninf_cfg.h. It leaves the W1C receiver interrupts alone. The 4.14 debug
dump cleared them, so these samples preserve cumulative flags.

## Stock clock interface

J10 libcam.halsensor.so SeninfDrvImp::dumpClk() at 0x5140c requests
GET_CSI_CLK (0xc0047355) with the following CKGEN IDs in order.

| CKGEN | Clock |
| --- | --- |
| 11 | CAM |
| 43 | SENINF |
| 23, 24, 25, 26 | CAMTG1 through CAMTG4 |
| 62, 63 | CAMTG5 and CAMTG6 |

Both GET_CSI_CLK and GET_ISP_CLK (0xc0047350) accept those IDs and return
measured kHz using the stock 26 MHz reference, divider four and integer
rounding. The code temporarily reserves TOPCKGEN +0x140, +0x17c and
+0x220..+0x227, checks the meter is idle, saves and restores its debug
selection and divider, and requires a real start and completion. It retries
a missed start once. A gated clock is zero. Unsupported IDs, active meters,
timeouts, empty results and lost selector state return errors. A failed
restoration blocks further measurements until unload. These operations
do not change the CAM or CAMTG PLLs, gates or parents. Reservations cannot
exclude firmware or another owner using uncoordinated direct MMIO. Keep this
as a bench test. The in-tree Cezanne MFG meter runs only during boot.

## Checks and limits

The build matches pinned HAL instructions, PLL-independent CKGEN IDs and
the stock MT6885 gate table against the actual merged test105 board tree.
Both GCC and Clang UBSan run the power, MUX, ABI, receiver and meter models.
Checks include both receiver reads across all eight pages, gate and power
loss between samples, 65535 nonzero counter values, unknown IDs, timeouts,
retry, zero and failed restoration. KMI and CRCs are checked against the
ACK, vendor and release tables. Missing vmlinux skips optional BTF.

This is an offline candidate. The user-mode client prints actual receiver
words and follows the eight stock clock requests. No client was run against
a phone. Idle samples cannot establish frame reception. Configuring the
sensor, CSI PHY and lanes, routing to RAW, DMA buffers, frame IRQs and the
Android capture path remain separate work. There is no production HAL node,
forced discovery, substituted camera inventory or synthetic frame data.
