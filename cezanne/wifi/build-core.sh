#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Build the J10 common wireless stack without invoking a vendor radio driver.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(realpath "$here/../..")
g=$(realpath -e "${GKI:-$HOME/cannon/gki-6.18.39}")
out=$(realpath -m "${RADIO_CORE_OUT:-$root/../out/radio-core}")
export PATH="$g/toolchain/clang-r596125/bin:$PATH"

release=$(<"$g/out/include/config/kernel.release")
if [[ -z "$release" || "$release" != "$(<"$g/out-vendor/include/config/kernel.release")" ]]; then
    echo "GKI and vendor kernel releases differ" >&2
    exit 1
fi
mkdir -p "$out"
cd "$out"
stage=$(mktemp -d "$out/core.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
mkdir "$stage/ko"
bash "$root/cannon/ack618/build-wlan-deps.sh" "$g" "$stage"
cp "$stage/rfkill.ko" "$stage/ko/"
tar xOf "$g/dl/system_dlkm_staging_archive.tar.gz" ./flatten/lib/modules/bluetooth.ko > "$stage/ko/bluetooth.ko"
(
    cd "$stage/ko"
    sha256sum -c - <<'DIGESTS'
d8f37bd36b24a7f94340b38c34ff4809c5859c6633fed96a756bed950b10f9de  rfkill.ko
d033c8a769672d32d38c2fe3bbe66f901a596f5e40fa1bd137dd9fde5277a0a4  bluetooth.ko
DIGESTS
)
llvm-strip --strip-debug "$stage/cfg80211/cfg80211.ko" -o "$stage/ko/cfg80211.ko"
for name in rfkill cfg80211 bluetooth; do
    mod="$stage/ko/$name.ko"
    magic=$(modinfo -F vermagic "$mod")
    deps=$(modinfo -F depends "$mod")
    want=rfkill
    if [[ "$name" == rfkill ]]; then want=; fi
    if [[ "$magic" != "$release SMP preempt mod_unload modversions aarch64" || "$deps" != "$want" ]]; then
        echo "Unexpected module metadata for $name ($magic, depends=$deps)" >&2
        exit 1
    fi
    for table in "$g"/{out,out-vendor}/Module.symvers; do
        modprobe --dump-modversions "$mod" | awk -v name="$name" '
            FILENAME != "-" {crc[$2]=$1; next}
            {count++}
            crc[$2]!=$1 {print name, "CRC error", $2, $1, crc[$2] > "/dev/stderr"; failed=1}
            END {
                if (failed || !count) exit 1
                print name, count, "import CRCs match", ARGV[1]
            }' "$table" -
    done
done

mkdir -p ko
cp "$stage"/ko/{rfkill,cfg80211,bluetooth}.ko ko/
cp "$stage/cfg80211/Module.symvers" cfg80211.symvers
sha256sum ko/{rfkill,cfg80211,bluetooth}.ko > SHA256SUMS
sha256sum -c SHA256SUMS
printf 'Wireless core modules for %s in %s/ko\n' "$release" "$out"
