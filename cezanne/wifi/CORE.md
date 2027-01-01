# J10 wireless core

## Build and stage

Run from the modules root with the prepared arm64 ACK build 17093686.
`GKI` defaults to `$HOME/cannon/gki-6.18.39`. The two output trees need
matching kernel releases and their own `Module.symvers`. The host also needs
kmod, GNU tar, Python 3, dpkg-deb, OpenSSL and the arm64 cross compiler.

```sh
export RADIO_CORE_OUT=../out/radio-core
bash cezanne/wifi/build-core.sh
(cd "$RADIO_CORE_OUT" && sha256sum -c SHA256SUMS)
aarch64-linux-gnu-gcc -O2 -static -s -Wall -Wextra -Werror \
    cezanne/wifi/test-core.c -o "$RADIO_CORE_OUT/test-core"
```

The builder keeps the original signed `rfkill.ko` and `bluetooth.ko` from
`dl/system_dlkm_staging_archive.tar.gz`. It builds external `cfg80211.ko`
from ACK using the existing `cannon/ack618/build-wlan-deps.sh` script.
It checks the release, dependencies and all import CRCs against both
`out` and `out-vendor`. The counts for this release were 59 for rfkill,
200 for cfg80211 and 250 for bluetooth. Load `ko/rfkill.ko` before
`ko/cfg80211.ko` and `ko/bluetooth.ko`. Keep `cfg80211.symvers` for the
separate WLAN driver build.

## Regulatory data

The ACK staging archive did not supply `regulatory.db`. Use the unmodified
Ubuntu resolute-updates package below. The script checks the archive and
file digests and verifies the detached CMS signature using only the
`wens` certificate shipped in ACK's `net/wireless/certs`. This verification
runs on the build host. The current external cfg80211 configuration leaves
`CONFIG_CFG80211_REQUIRE_SIGNED_REGDB` unset.

```sh
deb=wireless-regdb_2026.05.30-0ubuntu1~26.04.1_all.deb
curl -fSL "https://archive.ubuntu.com/ubuntu/pool/main/w/wireless-regdb/$deb" -o "$deb"
export REGDB_OUT="$RADIO_CORE_OUT/regdb"
bash cezanne/wifi/stage-regdb.sh "$deb"
(cd "$REGDB_OUT" && sha256sum -c SHA256SUMS.regdb)
```

To include the modules and database in a v4 build, run the following
from the modules checkout after downloading the package.

```sh
J10_RADIO_CORE=1 J10_REGDB_DEB="$deb" bash cezanne/build-v4.sh
```

For manual packing, pass `--radio-core` to pack.py.
Include all three staged files in the first-stage ramdisk under
`lib/firmware/` with mode 0644 before loading cfg80211. The package uses
the RGDB v20 format and includes the world (`00`) and China (`CN`) entries.
Leave the regulatory domain selection to the existing system.

| File | SHA-256 |
| --- | --- |
| regulatory.db | `2fb33ca0074db573e05ef7dd50bb45b63c0ff98b7e852e1105ebad536fae8e6b` |
| regulatory.db.p7s | `c941c08f51c93e46722293b85631604c3740d86c3de0c75f79aef50d2e919179` |
| regulatory.db.LICENSE | `aac5441a2957ad9688be622b5c3e6f73df25b6947159e45bc20752a234ad597f` |

## Registration check

Run `test-core` on the target after module initialization. It resolves the
nl80211 family, reads the global regulatory domain with `NL80211_CMD_GET_REG`
and queries `HCIGETDEVLIST`. It sends no radio commands and leaves radio
state unchanged. Exit bit 0 reports a failed nl80211 query and bit 1
reports a failed HCI query.

When the active country is `00`, compare the reply to these two data sets.

| Origin | Rules | First range in kHz |
| --- | ---: | ---: |
| ACK built-in world domain | 8 | 2402000–2472000 |
| Staged wireless-regdb world domain | 9 | 755000–928000 |

For other active country codes, compare against the matching database entry.
A successful query alone does not establish that the staged file loaded.

## Device tests on 085 and 086a

On the running `6.18.39-android17-6-g17b650a4e41b-ab17093686-4k` handset,
the three modules reached `Live`. The kernel created `/dev/rfkill` and
the `rfkill`, `ieee80211` and `bluetooth` classes. The initial probe
resolved nl80211 family 30 and returned a successful HCI ioctl with zero
Linux controllers. Family IDs can change. This first run logged
`failed to load regulatory.db` before the data files were staged. The
extended probe's GET_REG query was subsequently tested on the development
host under ASan and UBSan. The host returned the eight-rule world domain.

On 086a, the three modules initialized during boot. The target probe
returned the following results with exit status 0. The world rules match
the staged database, including the first range absent from the built-in
world domain.

```text
nl80211 OK, family=30
GET_REG country=00 rules=9 first=755000-928000 kHz
HCI ioctl OK, Linux controllers=0
```

These checks cover Linux control interfaces only. The MT6885 vendor
connectivity stack, WLAN interface, Bluetooth controller and Android HALs
still need separate validation. No Wi-Fi scan, association, Bluetooth
discovery or pairing was demonstrated by the core probe.
