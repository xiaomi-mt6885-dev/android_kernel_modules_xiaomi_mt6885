#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Extract the signed wireless-regdb 2026.05.30 package into a staging area.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
g=$(realpath -e "${GKI:-$HOME/cannon/gki-6.18.39}")
out=$(realpath -m "${REGDB_OUT:-$here/../../../out/radio-core/regdb}")
deb=$(realpath -e "${1:?pass wireless-regdb_2026.05.30-0ubuntu1~26.04.1_all.deb}")
mkdir -p "$out"
stage=$(mktemp -d "$out/regdb.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
cd "$stage"
cp -- "$deb" package.deb
sha256sum -c - <<'DIGEST'
09eb267396235ac61a902eca2631b4c16ee1436b853ecd271c5d0673dfe640be  package.deb
DIGEST
dpkg-deb -x package.deb unpack
cp unpack/lib/firmware/regulatory.db{,.p7s} .
cp unpack/usr/share/doc/wireless-regdb/copyright regulatory.db.LICENSE
sha256sum -c - <<'DIGESTS'
2fb33ca0074db573e05ef7dd50bb45b63c0ff98b7e852e1105ebad536fae8e6b  regulatory.db
c941c08f51c93e46722293b85631604c3740d86c3de0c75f79aef50d2e919179  regulatory.db.p7s
aac5441a2957ad9688be622b5c3e6f73df25b6947159e45bc20752a234ad597f  regulatory.db.LICENSE
DIGESTS
python3 - "$g/common/net/wireless/certs/wens.hex" <<'PY'
from pathlib import Path
import re
import sys

cert = Path(sys.argv[1]).read_text()
Path('wens.der').write_bytes(bytes.fromhex(''.join(re.findall(r'0x([0-9a-fA-F]{2})', cert))))
PY
openssl x509 -in wens.der -inform DER -out wens.pem
# Only accept the issuer from the ACK tree. Ignore certificates in the CMS.
openssl cms -verify -binary -inform DER -in regulatory.db.p7s \
    -content regulatory.db -certfile wens.pem -CAfile wens.pem -purpose any \
    -nointern -out /dev/null
install -m 0644 regulatory.db{,.p7s,.LICENSE} "$out/"
cd "$out"
sha256sum regulatory.db{,.p7s,.LICENSE} > SHA256SUMS.regdb
sha256sum -c SHA256SUMS.regdb
printf 'Verified wireless-regdb for ACK in %s\n' "$out"
