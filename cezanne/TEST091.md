# J10 test 091 device checks

The same Cezanne ran 4.14.357-perf--dev-g8adaba0b0ad8, then
6.18.39-android17-6-g17b650a4e41b-ab17093686-4k with SELinux enforcing,
then the original 4.14 again. The 091 pair includes local work in progress.
These full partition hashes identify the tested images, including the
display fix from e32ea28. Both matched device readback.

| v4 partition | SHA-256 |
| --- | --- |
| boot | `24255d31c5635dfddfb8e82cdf60909985089da855453cae77da5d77e6cfe261` |
| vendor_boot | `63e3c6261815705b56b15a66a4241e668770ae721029fcfb60d4f86648e88ffd` |

## Measurements on 091

* SensorService listed the same 41 entries as 4.14. The [NDK probe](sensors/ndk-probe.c)
  enabled and disabled all 33 visible handles on both boots. The same 20
  returned samples at rest with no timestamp errors. Accelerometer,
  magnetometer and gyroscope returned 332, 331 and 327 samples on 091.
  Light and proximity each returned two. Motion-triggered events such as
  step detection still need physical tests.
* The [AW8697 probe](haptic/ff-probe.c) returned 28 and 20 ms for RAM
  effects 4 and 5. Two Android 360 ms one-shots produced measured motion.
  At a requested 200 Hz, subtract the mean of each axis in each window,
  then take the square root of the sum of the three population variances.
  Times below are relative to the vibration command, on the boot clock.
* Both MT6360 channels passed manual off, 300 ms timeout and file close
  at 25 mA. Enable changed to 0x0a or 0x09 and returned to zero. Faults
  stayed at zero. This checks controller operation. Visible output and
  the camera-dependent quick settings tile remain unverified.
* After first unlock, SYSRQ on the display settings screen created a
  348861-byte MediaStore JPEG with is_pending=0. Readback decoded at
  1080 by 2400. The test image was removed afterwards.
* The display went inactive during a 65 second screen-off sample and
  resumed at 120 Hz with unchanged SurfaceFlinger and composer PIDs.
  This measures one wake and the reported refresh rate. It cannot
  establish long-term wake reliability or sustained rendering speed.
* The modem reported MOLY.NR15.R3.TC8.PR5.SP.V4.P50. The SIM loaded
  with NR SA and both voice and data registration in service.
  No voice call or mobile data throughput test was performed.
* The battery reported 362 cycles. The USB SDP input limit was 500 mA
  and observed input was about 420 mA. Five screen-on current samples
  averaged -226 mA. Over 64.72 seconds with the display off, CAR
  changed from -348 to -343 in 0.1 mAh units. This short observation
  does not establish sustained charging or fast charging.

| Pulse | -500 to -100 ms | +80 to +380 ms | +600 to +900 ms | Active / higher baseline |
| --- | ---: | ---: | ---: | ---: |
| 1 | 0.0111 m/s² | 1.8287 m/s² | 0.0107 m/s² | 165.4 |
| 2 | 0.0115 m/s² | 1.8116 m/s² | 0.0103 m/s² | 157.9 |

## Open failures

| Check | 091 | Restored 4.14 |
| --- | --- | --- |
| ConnInfra ready | no | yes |
| Wi-Fi | disabled, no wlan0 | associated |
| Bluetooth | off, 7 crashes during HCI initialization | on, 0 crashes |
| Camera service | 0 devices | 7 devices, 3 normal |

The 091 vendor ramdisk contained 101 kernel modules. It loaded the
wireless core, CONN clock and BTIF transport. It omitted emimpu, connfem,
conninfra, wmt_chrdev_wifi, wlan_drv_gen4m and bt_drv_6885. The vendor
copies of conninfra and bt_drv_6885 failed insertion. Both and the
vendor WLAN driver carried a 4.14.186 vermagic. Keep the framework
setting, driver registration and actual connectivity as separate checks.
