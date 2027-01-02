# Cezanne J10 lens actuators

This optional ACK 6.18.39 module implements a subset of the MediaTek 4.14
lens ioctl interface. It has no automatic loading alias. The stock DT
identifies two buses and their power supplies. It does not identify the
installed actuator models.

| Module parameter | Device | Stock DT client | Supply on FAN53870 |
| --- | --- | --- | --- |
| `main_model` | `/dev/MAINAF` | I2C2, camera_main_af@18 | vcamwaf, L7 |
| `sub2_model` | `/dev/SUB2AF` | I2C8, camera_sub_two_af@18 | vcamtaf, L6 |

Each parameter is empty by default. Set one or both only after identifying
the fitted parts. Accepted names are `DW9800AF` and `DW9714AF`. The module
rejects unknown names and an entirely empty configuration. Each enabled
side requires the original node, adapter, address and supply links. Probe
reserves the actual 7-bit wire address 0x0c separately and leaves the DT
client at 0x18. Probe and open perform no I2C transfers. Each misc device
requests mode 0600 and allows a single open.

## Power and motion

An external camera owner must hold the correct sensor and VCM supplies for
the entire session. The driver only reads the bound `cez-fan53870` regmap.
It neither enables rails nor changes voltage. It checks the LDO enable bit
before and after reading VSET. Only selector 179 (2,804,000 µV) passes.
These register checks cannot measure the physical voltage or detect every
power interruption between samples. The owner must prevent power cycling.

1. Select the matching model with `AFIOC_S_SETDRVNAME`. A mismatch disarms
   the session. `AFIOC_G_GETDRVNAME` checks a supplied model name and returns
   the lowercase driver folder. Both operations return 1 on success.
2. `AFIOC_S_SETPOWERCTRL(1)` checks the supply twice, 5 ms apart. It
   authorizes movement without issuing a VCM command. Zero disarms.
3. Set calibrated infinity and macro bounds with `AFIOC_T_SETINFPOS` and
   `AFIOC_T_SETMACROPOS`. The electronics accept codes 0 through 1023.
   These limits constrain requested targets. Initialization and parking
   retain the model-specific intermediate positions from the stock driver.
4. The first `AFIOC_T_MOVETO` starts initialization. Main DW9714AF uses a
   two-byte word. Sub2 DW9714AF uses a three-byte register write and its own
   setup. Both DW9800AF paths use register 0x03. For an initial target of
   512 the port explicitly sends 03 02 00 on both sides. Stock 4.14 only
   cached that initial target. Every successful write must transfer the
   full command and pass the supply checks before and after the transfer.
   A transfer or supply failure disarms the session.
5. `AFIOC_G_MOTORINFO` reports the last acknowledged target. It returns
   `-ENODATA` before the first successful move or after disarming. The
   position and status flags do not measure mechanical movement or focus.
6. Use `AFIOC_S_SETPOWERDOWN` while the rail is still held to request the
   selected model's stock Release parking sequence. This explicit operation
   returns zero on success and disarms the session. Its semantics differ
   from the 4.14 main driver's global powerdown and extend the sub2 handler.
   `AFIOC_S_SETDRVINIT`, close, suspend and removal disarm without parking
   or sending any VCM command. Resume requires a fresh power check.

## Host verification

Run from the Cezanne modules checkout with the sibling stock source,
`../backups/live.dtb` and a prepared ACK tree available. Set `GKI_ROOT`
to override the default `$HOME/cannon/gki-6.18.39`.

```sh
export AF_OUT=../out/j10-069/all105/camera/af
bash cezanne/camera/af/build.sh
for dt in read104.dtb combined/merged.dtb extended/merged.dtb; do
    for cc in gcc clang; do
        CC="$cc" bash cezanne/camera/af/test.sh "../out/j10-069/all105/$dt"
    done
done
```

The build checks the import list, KMI symbols, prebuilt symbol CRCs,
dependencies, aliases and module hash. Tests compile the four original
stock move and release implementations alongside the new motion code and
ioctl handlers. They compare 4,096 traces, cover the two initial 512
differences above, inject transfer and supply faults, and exercise both
stock ABI headers, board wiring, bounds and session lifetime under UBSan.

Device binding, actual actuator models, voltage tolerances, calibration,
mechanical travel, optical focus and Android camera HAL integration still
need device validation. OIS and the front-camera lift motor are separate.
