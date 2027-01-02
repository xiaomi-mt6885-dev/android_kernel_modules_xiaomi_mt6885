# Cezanne MT6359P ACCDET bench candidate

Run `./build.sh && ./test.sh` in this directory. Output lives in
`../../../out/j10-069/all106/accdet/`. This is an independent alternative to
the 106 FSA module. The build starts from the unmodified 105 source, applies
the existing 106 switch patch in staging, checks its SHA-256 and applies
`accdet.patch` there. There is one module and one BUS_HOST input named
ACCDET. Keep this candidate out of the boot image until its prerequisites
are established. Do not load two drivers for the FSA or the jack.

## Implementation

- A genuine TCPM audio accessory event and the existing FSA routing check
  precede detection. The original mux and USB restoration functions stay
  intact. The extra poller is freezable and stops on detach or shutdown.
  It discards ADC samples from an earlier insertion after rapid replug.
- The bench DTB adds five FSA consumer properties. The gate references the
  pwrap device owning the regmap. The remaining references select the
  MT6359P AUXADC logical channel 9 and the MT6359P efuse provider. No MFD
  private structures are accessed. The script removes the five properties
  on another copy and compares the whole sorted tree with test105.
- Register definitions come from the 6.12 MT6359P codec and MFD headers.
  Observe ACCDET_CON1 bit 0 and AUDENC_ANA_CON16 enable, VREF 5 and normal
  voltage before reading ACCDET_CON25 bits 7:6. The companion never writes
  the PMIC, claims IRQs or enables MICBIAS. The existing IIO and NVMEM
  providers still perform their own normal conversion and read cycles.
- The stock MT6359 accdet.c three-key configuration uses the original
  /accdet 0, 80, 220, 400 mV boundaries. AB 00 indicates a headphone until
  a confirmed AB 01 upgrades it to a headset. Subsequent 01 to 00 can
  report KEY_MEDIA, 257 or 258. Release occurs on 01, unplug, read failure
  or route loss. The scan codes match the stock driver. The optional
  four-key and CDD builds are outside this board profile.
- Two samples at least 12 ms apart must agree before a new mic or button
  event. An active headset is sampled every 24 ms, other valid states
  every 100 ms. Detection stops after 25 consecutive failures 200 ms apart.
  A missing or unpowered detector falls back to headphone only. Missing
  calibration or IIO disables buttons. Row 109, low byte, uses the stock
  signed half-offset including its strict greater-than-128 comparison.
  The vendor ADC may mask a timeout, so compare each processed voltage
  with ADC5 ready bit and raw 12-bit conversion at 1.8 V full scale.
  No claim of freshness is possible if the provider itself returns stale
  data with the ready bit still set.

## Validation and remaining dependencies

Build checks the Android KMI list and three symbol-version tables. GCC and
Clang UBSan tests exercise the staged poller and input functions against
mock I/O. They cover all 256 offset bytes and 4096 raw codes, 401 mV levels,
slow insertion, pressing while unplugging, replug during conversion, failed
conversions, missing calibration, routing errors and bounded fallback.
Seven bad DT variants are rejected. Checksums cover the stripped module,
bench DTB and reference load order. There is no flashable image here.

PD096 remains fixed sink. A real passive adapter event has not been
demonstrated. The 6.18 port also needs a verified external owner to set up
detector clocks, mode, debounce and MICBIAS. The read-only gating can reject
a powered setup whose bias is controlled differently. Real earphone routing,
input mapping in Android, ADC freshness, button timing, suspend and power
cost still require hardware verification. No CC or PD setting changed.
