# J10 Type-C analog output candidate for 106

Run `./build.sh && ./test.sh` in this directory. The script copies the pinned
105 FSA source into `out/j10-069/all106/typec-next/build/`, applies
`fsa.patch`, builds an arm64 module with two jobs and checks imports against
both reference CRC tables and the Android KMI list. GKI, TYPEC_AUDIO_BASE
and TYPEC_AUDIO_OUT override the default paths.

## Integration

The candidate outputs are `ko/j10-fsa4480.ko` and `graphics.load` under
`out/j10-069/all106/typec-next/`. Replace the 105 module with this one
and move its one load entry immediately before `j10-tcpm`. The generated
list preserves the relative order of all other 105 combined entries. For
a different base apply just that move to its own list. The 105 image,
source and DTB remain unchanged. Do not apply the static FSA graph option
in peripherals/patch_dt.py. In a future full PMIC ACCDET port, remove the
fallback input registration here so only one driver reports the jack.

## What changes

- The board, address, UART pin states, switch identity read, stock ACCDET
  link and connector must pass probe. Successful registration adds one
  direct `mode-switch` phandle to the live connector before TCPM binds.
  Linux 6.18 accepts this through fwnode_connection_find_matches() and
  typec_mux_match(). The property is withdrawn on device removal. OF owns
  its lifetime including deadprops. An absent switch creates no static
  dependency. A late driver refuses to change an already bound TCPC.
- Only a non-altmode TYPEC_MODE_AUDIO from TCPM starts the stock 4.14
  FSA4480 switch sequence. After 200 ms the driver checks the three-pole
  indication and confirms register 0x06 low nibble 0xa before reporting
  SW_HEADPHONE_INSERT on a BUS_HOST input named ACCDET. Removal clears
  headphone and microphone switches and restores the stock USB path.
- Stock drivers/misc/fsa4480.c checks the physical switch when a USB
  partner attaches. The previous candidate only restored routes set by
  that driver instance. The new candidate also handles a warm reset that
  left the switch in analog mode. On TYPEC_STATE_USB without an active
  route, 0x06 must read back as headset (low nibble 0xa) before the
  switch is reprogrammed. Debug, SAFE and alternate modes do not trigger
  this check. A running USB path (0x5), an unrecognized state and a read
  error cause no writes on an idle switch.
- After USB restoration, the driver checks for 0x5 and logs mismatches.
  A failed read or mismatched status schedules a fresh read first. A
  failed write or pin transition retries the release sequence. The budget
  is three 50 ms retries. A new mode cancels any pending read-only check
  so a rapid audio replug cannot be undone by the old check.
- No TCPC register, PDO, VBUS, source role, OTG, codec bias or PMIC writes
  are added. No alternate power policy is enabled.

## Evidence and limitations

GCC and Clang UBSan each test the actual patched routing, work, stop and
property publication functions with simulated I/O, scheduling and OF.
Coverage includes 1,024 jack/status combinations, all 256 possible USB
status bytes, 15 individual I/O faults and 32 publication and allocation
cases. The tests simulate a retained headset route on warm boot, ACKed
writes that leave the switch stuck, intermittent reads, a rapid replug,
stale work, bounded retry and shutdown. The ACK CC decoder confirms CC_STATUS 0x05 with local
Rd/Rd is two default Rp indications. No Rd/Rd combination yields Ra/Ra.
The test only injects TYPEC_MODE_AUDIO to exercise downstream behavior.

**The current PD096 fixed sink may never detect a passive adapter.** This
candidate tests the path from an authentic TCPM event onward. Actual
notification, connector enumeration, switch operation, Android routing,
playback and USB/charging recovery still need hardware validation. A routed
output cannot establish a microphone. Four-pole classification, powered
MT6359P AB sampling, buttons and MICBIAS management remain unimplemented.
No image was flashed or booted for this candidate.
