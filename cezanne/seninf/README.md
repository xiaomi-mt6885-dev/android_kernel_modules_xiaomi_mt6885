# J10 CAM power and SENINF diagnostic

This is a manual ACK 6.18.39 diagnostic for Cezanne. It has no device
node and performs a single finite transaction at module load. Keep it
out of automatic load lists. Do not run it while another camera driver,
camera service or application is using the hardware.

## Build and check

Run `bash cezanne/seninf/build-power.sh` in the modules checkout. GKI
selects the ACK checkout. SENINF_OUT overrides the default directory
`../out/j10-069/seninf086`. The build runs a host-side register model
against the same power functions as the module and compares the imported
symbol CRCs with both the vendor build and ACK release tables.

Load j10-sen-test.ko manually with stage=0. Check the messages for
status=0 and restored=1. Remove j10_sen_test after each successful
load. Stop at any failure or unexpected register value. Repeat using
stage=1, then stage=2. Stage 0 checks resources and reads the handoff.
Stage 1 cycles only the domain. Stage 2 also enables the LARB and SENINF
clocks and reads three SENINF MUX words. No stage writes SENINF registers.

## Hardware constraints

The MT6885 GPL drivers/clk/mediatek/clk-mt6885-pg.c CAM sequence and
enable_subsys_hwcg() define the domain, protection masks and LARB gates.
The DT checks require the J10 clock IDs, eight separate SENINF resources
and the expected always-on register ranges. The controller acquires its
own CAM and SENINF resources. It requires the original boot clock
selectors, active MDP and DIS, idle RAW blocks, disabled CAM and clear
protection enables. It leaves parent domains, PLLs and TOP selectors
unchanged. Power-down waits for all four protection acknowledgements
and the SRAM acknowledgement before removing power.

J10 INFRA STA1_2 at 0x724 reads 7 with CAM off, 6 with CAM on and 7
after shutdown. The stock driver checks bit 1 on assertion and does
not poll that bit on release. This diagnostic keeps the stock bit 1
writes, polls the actual enables and also requires bit 0 to fall before
camera bus access. Bit 0 is never written. It also checks that the
corresponding STA1_1 and STA1_MM bits have cleared.

## Device results

On the J10 running ACK 6.18.39, stage 0 passed. An earlier stage 1
probe expecting bit 1 of STA1_2 to clear timed out and restored the
handoff. The corrected diagnostic (SHA256
f8dfb29c6b6790ed7409450e25e8564bfb1ced5d4ab6fa8b2663f773c89fec1a)
passed stages 1 and 2 with status=0 and restored=1 on each. The host
model checked 147 rejected preconditions, 65 injected poll failures
and seven blocked release combinations.

| Register | Before | Powered | After |
| --- | --- | --- | --- |
| Both SPM status words | 10780ffd | 10f80ffd | 10780ffd |
| CAM_PWR_CON | 00001112 | 0000000d | 00001112 |
| INFRA STA1_2 | 00000007 | 00000006 | 00000007 |
| INFRA STA1_MM | 55554815 | 55554800 | 55554815 |

Stage 2 sampled CG 0003fef2, SENINF +0x410 0000ffff, +0x4a0 00000000
and +0x4a8 00000000. This establishes powered register access only.
Camera discovery, image streaming and capture need separate checks.
