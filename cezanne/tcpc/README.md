# MT6360 Type-C status on Cezanne

From the modules checkout, run

```sh
CC=gcc bash cezanne/tcpc/test.sh ../out/j10-069/combo086a/merged.dtb
CC=clang bash cezanne/tcpc/test.sh ../out/j10-069/combo086a/merged.dtb
TCPC_OUT=../out/typec bash cezanne/tcpc/build.sh
```

The host test compiles the production module with a simulated I²C bus and
uses register definitions from the ACK tree. It verifies the board, bus,
address and DT node, driver exclusion, register order, errors, consistency
and Rp decoding. The build checks every imported symbol against a short
allowlist and validates the symbol versions against the ACK build.

Load j10-tcpc.ko on demand. The module does no I²C transfers until a read
of /sys/module/j10_tcpc/parameters/status. Read twice, also record the
charger's usb_type, voltage_now, current_now and input_current_limit,
then unload j10_tcpc. Keep this diagnostic out of normal boot. It does
not register an I²C driver, create a client, request interrupts, clear
alerts, configure the port, initiate PD, or change charging limits.

On each read the observer locks the existing unbound 5-004e client,
checks VID 0x29cf and PID 0x6360, then reads the same six single-byte
registers twice. A changing sample returns EAGAIN. Two matching reads
only check register consistency during the transaction. They do not
establish attachment stability over time.

| Register | Interpretation |
| --- | --- |
| ROLE_CTRL 0x1a | DRP bit 6 and CC1/CC2 terminations in bits 1:0 and 3:2 |
| CC_STATUS 0x1d | Toggling bit 5, DRP result bit 4, raw CC1 and CC2 |
| POWER_STATUS 0x1e | vbus_det bit 3, vbus present bit 2 |
| MODE_CTRL2 0x8f | Shipping mode off bit 5, automatic idle bit 3 |
| MODE_CTRL3 0x90 | Low power bit 3, analog VBUS detection bit 1 |
| MT_ST1 0x9b | VBUS_VALID bit 5 per 6.12, VBUS_SAFE0V bit 1 in both trees |

Stock 4.14 tcpc_cezanne/tcpc_mt6360.c checks POWER_STATUS bit 2 in
mt6360_get_power_status. The 6.12 mt6360_vbus_change_helper reads
MT_ST1 instead. The observer exposes both indications separately. A
candidate Rp needs a single active pin, a sink termination and TCPCI
VBUS present. Transitions, low power, an inactive analog circuit or a
conflicting safe-zero indication keep Rp unknown. Neither an Rp value
nor an ambiguous CC sample should override BC1.2 or raise input limits.

## J10 086a with a PC

Two reads of the original three-register observer agreed on role=0x0a
(Rd/Rd), cc=0x00 (both open), power=0x08 (detection enabled, VBUS
present clear). The MT6360 charger simultaneously reported SDP,
4818750 µV, 417500 µA and a 500000 µA ceiling. This is about 2.01 W at
the input. The TCPC sample alone cannot establish a disconnected cable.

The 4.14 driver initializes cable-type detection before reset, sets up
alerts, starts the Type-C state machine and includes water detection on
J10. Its active MODE_CTRL3 configuration sets bandgap, current reference,
VBUS detector and oscillator bits (0x87). J10 086a leaves the Type-C
client unbound. Firmware state can persist and the Rd/Rd value alone
does not establish that those initialization steps ran. Keep the charger
ADC as the independent voltage check and use the extra mode reads to
distinguish a sleeping controller from disagreeing status indicators.

### Extended readback on the same boot

The six-register observer returned the same values twice. ROLE_CTRL,
CC_STATUS and POWER_STATUS matched the first run. MODE_CTRL2 was 0x52,
MODE_CTRL3 was 0x87 and MT_ST1 was 0x00. At the charger, VBUS was
4825000 µV and IBUS was 420000 µA (2.03 W) on SDP with a 500000 µA
input ceiling.

MODE_CTRL3 matches the active value, with low power clear and the
analog VBUS detector enabled. MT_ST1 indicates neither VBUS_VALID nor
VBUS_SAFE0V. In MODE_CTRL2, SHIPPING_OFF (bit 5) is clear. The stock
mt6360_tcpc_init calls MT6360_REG_MODE_CTRL2_SET(1, 0, 2), yielding
0x72 with PD revision 3 messages or 0x32 without them. Both set bit 5.
The missing bit is a concrete difference from the initialized state.
These readings do not prove that toggling it alone would restore CC or
VBUS sensing. Recheck after the full controller initialization sequence
and compare both cable orientations before using Type-C status in any
policy. No register was changed in this observation.
