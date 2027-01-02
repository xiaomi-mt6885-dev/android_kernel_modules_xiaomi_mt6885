# MT6885 BTCVSD for J10

Run `./build.sh` then `./test.sh [merged.dtb]` here. Default output is
`out/j10-069/all105/btcvsd`. The default DT fixture is `all105/read104.dtb`.
Overrides include `GKI`, `VENDOR`, `AUDIO_BASE` (directory of existing sound
modules), and `BTCVSD_OUT`. Builds use source copies and pinned patch inputs.
The machine is based on the 6.12 vendor source with J10 CS35L41 support.
The platform is adapted from ACK 6.18.39, with J10 behavior checked against
`stock/sound/soc/mediatek/common/mtk-btcvsd.c` and `mt6885/mt6885-mt6359.c`.

Load `mtk-btcvsd.ko` before the replacement `mt6885-mt6359p.ko`. No DT
change is required on 104. The machine keeps all existing links in order.
It adds the BTCVSD link at the very end only if the original named platform
is registered, after MTK speaker scans are complete. A late-loaded platform
does not add a link to an already bound card. Revert by restoring the
original machine and omitting the platform.

The ten mixer controls, CVSD/mSBC codec gating and TX underflow behavior
follow 4.14. The level-high IRQ stays disabled through probe. Enabling bypass
quiesces the IRQ instead of continuing to access the controller. J10
requires disable_write_silence=1, so there is no hw_free SRAM write. Mute
is written only to the current slot. The machine reuses dummy CPU and codec
DAIs. The platform uses read/write interleaved transfers with full packets,
60 bytes TX and 32 bytes RX. Loopback is exclusive with open PCM streams.

The build checks imported CRCs against the prepared and reference GKI tables,
the ABI list, and actual provider modules in the original audio package.
The test compiles the patched IRQ functions against mock primitives with
GCC and Clang UBSan and checks the DT, mixer names and link order. This is
host validation only. On the phone verify the original card and PCM order,
the added BTCVSD PCM and mixer names, HAL device selection, IRQ delivery and
counts during a call, both directions over CVSD and mSBC, and clean hangup.
An operational BT controller and matched HAL are required for a call.
This module does not handle A2DP or implement the BT radio transport.
