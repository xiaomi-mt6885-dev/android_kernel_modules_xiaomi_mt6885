# Cezanne read-only CAM_CAL

Run `bash cezanne/camera/cal/build.sh` from the modules repository.
`CAL_DT` selects the merged DT and `CAL_OUT` the output directory.
The build checks 4.14 EEPROM routes, transfer bounds, short transfers,
host fault tests and both module CRC tables.

| Device | Bus | 7-bit address | Sensor ID |
| --- | --- | --- | --- |
| camera_eeprom0 | 2 | 0x50 | 0x0682 |
| camera_eeprom1 | 4 | 0x54 | 0x3143 |
| camera_eeprom3 | 8 | 0x52 | 0x559b |
| camera_eeprom4 | 4 | 0x51 | 0x1337 |

The module registers mode 0400 misc nodes under /dev. Probe runs no I2C
transactions. The CAM_CAL v2 sensor ioctl validates the fixed route.
Reads use 16-bit offsets in an 8192-byte window and at most 1024 bytes per
transfer. There is no EEPROM programming or regulator control. Physical
reads require the relevant power rails. Check SELinux and factory data
validity separately before HAL use.
