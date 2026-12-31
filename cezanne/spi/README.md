# J10 SPI1 and Goodix socket

Build from the modules root with `bash cezanne/spi/build.sh`. Run
`python3 -B cezanne/spi/test.py` after generating the reference Cezanne
base DT and extracting its matching stock overlay into `../out`. The tests
exercise the clock implementation with mocked registers, merge the stock
overlay and reject incorrect supply, pad and interrupt references.

The build stages the ACK 6.18.39 MediaTek SPI host and the local MT6360
regulator source under `../out/spi067/build`. It checks both input digests
before applying the patch and checks each module's imports against GKI.
The resulting modules are in `../out/spi067/ko`.

## Integration

* In the packer, import `patch` and `verify` from `spi.dt`. Call `patch(dt)`
  after wiring MT6360 and before applying the stock overlay. Call
  `verify(merged)` after the merge. Leave the DTBO unchanged.
* Package the new `mt6360-regulator.ko` in place of the previous one in
  the next test ramdisk. LDO2 supplies the touchscreen, so never unload
  the running regulator. The new module registers LDO2 first, then adds
  LDO1 from its stock VFP profile. A failure adding VFP releases only
  the new resources. Confirm that touch still works and that the VFP
  regulator is present before proceeding.
* Test `j10-spi1.ko` separately after boot. This controller is restricted
  to the J10 binding and MMIO at 0x11010000. It reads the inherited SPI
  rate and keeps the existing mux selection shared with other controllers.
  A gated or unavailable parent stops probe. Check for spi1.0 and the
  inherited clock rate in the kernel log before loading the diagnostic.
* `j10-fp-check.ko` is an optional diagnostic. Look for the kernel message
  "J10 resources OK" and a successful bind to spi1.0. It checks the VFP
  supply and 3.0 V support, GPIO15 interrupt and the four pinctrl states.
  It performs no SPI transfer, reset or power enable. Remove the diagnostic
  before testing any functional Goodix driver. Keep it out of boot images.

The stock configuration selects GF3658 and enables CONFIG_GODDIX_G6_SENSOR.
The stock goodix/gf_spi_tee.c requests 3.0 V with that configuration. A
successful resource check would leave actual power, pinmux, SPI transfers,
Goodix driver and HAL integration unverified.
