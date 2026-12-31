# J10 XMUSB350 diagnostic

Run bash cezanne/xmusb/build.sh from the modules checkout.
Load cez-xmusb350.ko on demand to inspect the 9-0035 client under
/sys/bus/i2c/devices. Read qc35_chg_type, qc35_error_state,
vin_raw and vin_mv there. The VIN attributes sample separately.

On J10 067 the detector returned type 3 (SDP) and error 0 on a USB
host. VIN was approximately 4.7 V. No high-voltage request was made.
Unload cez_xmusb350 when finished. Keep this diagnostic out of the
ramdisk as it binds the client required by the J10 MT6360 input policy.
