# Rebuild and verify J10 test 105

Use a Linux filesystem, the existing 104, PD096 and ARM64 artifacts and a fresh output path. Run from the workspace containing the `modules/` checkout and the `out/` directory. None of these commands flashes a device.

    j=$PWD/out/j10-069
    a=$j/all105
    s=$PWD/modules/cezanne
    g=$HOME/cannon/gki-6.18.39
    base=$j/bt104/offline-v4/vendor_boot.img
    overlay=$j/pd096/pack/overlay.dtbo
    GKI="$g" AUDIO_DSP_OUT="$a/audio-dsp-lk" bash "$s/audio-dsp/build.sh"
    python3 -B "$s/integrate/pack.py" --base "$base" --overlay "$overlay" --artifacts "$a" --gki "$g" --profile sco-lk --out "$a/rebuilt-lk"
    python3 -B "$s/integrate/test.py" --base "$base" --overlay "$overlay" --artifacts "$a" --gki "$g"
    bash "$s/integrate/host.sh" "$a"
    python3 -B "$s/integrate/accept.py" "$a"
    python3 -B "$s/integrate/coverage.py" backups/live.dtb backups/config.gz "$a/read104.dtb" "$a/links104.txt" "$a/sco-lk" "$g" "$a" "$a/device/lk/links105.txt"

The six saved profiles are cumulative. radio adds GPS and FM. board adds PWM, IR, calibration EEPROMs, two private camera nodes and DVFS readings. extended adds NFC and FSA and replaces the I2C clock provider. combined adds auxiliary sensors, ADSP memory, audio IPI and VOW. sco inserts BTCVSD before the updated machine driver. sco-lk only replaces the ADSP memory module with the boot-tested LK fix. Keep the first audio-dsp artifacts intact when replaying the comparison.

The first-stage checks cover the seven early modules in init.c on a successful UFS boot and all ordered graphics.load entries. The host checks parse actual exports and both vmlinux CRC tables. accept.py checks saved phone evidence. The separate root-level KSU file stays byte-identical to the input. Boot completion and device binding alone do not certify any end-to-end feature.

Collect either bus snapshot in an authorized phone shell and redirect stdout to a file on the host.

    for b in platform i2c spi spmi; do
        for d in /sys/bus/$b/devices/*; do
            [ -e "$d/of_node/compatible" ] || continue
            echo "$d/of_node"
            if [ -L "$d/driver" ]; then echo "$d/driver"; fi
        done
    done | xargs -n 70 ls -ld
    echo END
