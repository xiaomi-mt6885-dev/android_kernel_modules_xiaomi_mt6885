# J10 MT6635 FM

Use the Xaga 6.12 connectivity/fmradio source pinned by build.sh. The patch is applied to a staged copy. CONNINFRA points to the compiled ConnV2 provider used by bt104. Run from the modules tree with a fresh FM_OUT.

    GKI="$HOME/cannon/gki-6.18.39" FM_SRC=/path/to/fmradio CONNINFRA=/path/to/connv2 FM_OUT=/tmp/j10-fm bash cezanne/fm/build.sh
    CC=gcc bash cezanne/fm/test.sh /tmp/j10-fm/src
    CC=clang bash cezanne/fm/test.sh /tmp/j10-fm/src

The J10 patch handles MT6885 host ID, 0x2001 CONNAC2x, IRQ mapping lifetime, initialization failure propagation, allocation cleanup and first-open reset registration. The 108 imports include 13 ConnInfra references. See ../integrate for packaging. Both 105 boots loaded the driver. The final boot bound the FM platform and exposed /dev/fm. Device firmware access, tuning and audio have not been tested.
