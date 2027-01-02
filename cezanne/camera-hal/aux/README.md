# Secondary camera ID and mode queries

`bash cezanne/camera-hal/aux/build.sh` accepts `AUX_DT` and `AUX_OUT`.
The generator reads the stock 4.14 tables for 17 modes. Host tests cover
ID transfers, injected errors, mismatches and descriptor queries.

| Slot | Sensor | Check |
| --- | --- | --- |
| 1 | S5K3T2 Sunny | 0x3142 with EEPROM1 byte 1 equal to 1 selects 0x3143 |
| 2 | OV02B1B Ofilm | 0x002b on page zero |
| 3 | S5K5E9 Sunny | 0x559b |
| 4 | HI1337 Sunny | 0x1337 |

The module registers /dev/j10-aux-camera. Loading it performs no sensor
transactions. The privileged client j10-aux-camera-check takes one slot
number from 1 to 4. It requires an existing powered handoff with reset
released and the expected 24 MHz clock. A cold handoff returns EHOSTDOWN.
No rail startup, GPIO writes, motor movement or image capture is provided.

The most recent successful selection belongs to a single open file.
Every valid SET_DRIVER selection rechecks hardware. A failed measurement
invalidates that file's previous selection. Descriptor lookups on the same
file reuse only that measurement and cannot establish continuous power.

Gain range, base ISO and minimum shutter queries follow the three 4.14
feature layouts described in ../README.md. All four sensors report gain
64 through 1024 and ISO 50. OV02B1B supplies the third minimum-shutter
word. The other three sensors leave it untouched and accept a two-word
request as well. Host tests cover all 17 modes, stale selection after a
lost handoff, independent files and malformed requests.
