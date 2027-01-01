# J10 CS35L41 regression tests

Run from the modules root. Set `GKI` to the directory containing the
`common` kernel tree if it differs from `$HOME/cannon/gki-6.18.39`.
The optional merged DTB check uses `fdtget`.

```sh
CC=gcc bash cezanne/audio-test/test.sh
CC=clang bash cezanne/audio-test/test.sh /path/to/merged.dtb
```

The script applies `cezanne/j10-amp.patch` to temporary copies of the ACK
codec sources. It compiles the resulting `cs35l41_pcm_hw_params()` and
`cs35l41_set_pdata()` with an in-memory regmap and UBSan. The 20 cases
cover both directions, 16/24/32-bit formats, property presence, register
errors and the unchanged behavior on other boards. The DTB check confirms
that only the speaker at I2C7 address 0x40 requests PCM inversion.

## Hardware checks

Build the modules with `bash cezanne/audio.sh`. The board forces I2S3
to S32_LE. The J10 amplifiers expect 32-bit slots with 24 valid bits.
During playback, confirm `Invert Class D Switch` is on for the main
speaker and off for `RCV`. Check that the two original gain controls retain
their vendor values. If regmap debugfs is available, read SP_FORMAT
(0x4808, bits 31–24), SP_RX_WL (0x4840, bits 5–0) and AMP_DIG_VOL_CTRL
(0x6000, bit 14). Expect 32, 24 and the per-amp polarity respectively.
No gain, DSP protection or volume settings need to be changed.

The host checks do not evaluate audibility, distortion, microphone
routing or loudness. Compare the same source, media volume and physical
placement when measuring on the phone.

Build 086a on J10 reported 0x20180200 and 0x18 for SP_FORMAT and
SP_RX_WL on both devices. AMP_DIG_VOL_CTRL was 0xc004 at 0x40 and
0x8004 at 0x41. The mixer retained 18/17 and 817/817. A foreground
Android AudioTrack played 57600 stereo frames at 48 kHz. AudioRecord
on the built-in microphone detected the two test frequencies in order.
The levels differ from 4.14. This check does not measure sound quality.
