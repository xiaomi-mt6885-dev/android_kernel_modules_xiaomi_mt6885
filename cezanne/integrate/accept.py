#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Verify captured boot evidence against the delivered J10 image."""
from pathlib import Path
import hashlib
import re
import sys
import pack


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


a = Path(sys.argv[1])
d = a/'device/lk'
before = (a/'device/before.txt').read_text()
after = (d/'after.txt').read_text()
logs = (d/'boot.log').read_text()
names = (a/'sco-lk/graphics.load').read_text().split()
expected = [*pack.EARLY, *names]
loaded = re.findall(r'cezanne: module (\S+) rc=(-?\d+)', logs)
require(len(names) == 116 and loaded == [(n, '0') for n in expected],
        'missing, failed or out of order first-stage modules')
live = set((d/'modules.txt').read_text().split())
require(all(n.replace('-', '_') in live for n in names), 'module disappeared')
require(after.startswith('cezanne\n1\nstopped\n6.18.39-') and '\nEnforcing\n' in after, 'Android state')
require(after.splitlines()[5] not in before, 'same boot')
require('j10-adsp: 10 shared blocks, 0x9b5800 bytes of 0x9c0000' in logs, 'wrong ADSP memory')
require('BTCVSD' in after and 'playback 1 : capture 1' in after, 'missing PCM')
require(not re.search(r'CFI failure|Kernel panic|BUG: unable to handle|Oops: [0-9]', logs), 'kernel fault')


def digests(text):
    return {name: h for h, name in re.findall(r'([a-f0-9]{64})  /dev/block/by-name/(\w+)', text)}


old, new = digests(before), digests(after)
require(old['vendor_boot'] == pack.BASE, 'unexpected base')
expected_hash = hashlib.sha256((a/'sco-lk/vendor_boot.img').read_bytes()).hexdigest()
require(new == {**old, 'vendor_boot': expected_hash} and set(old) == {'boot', 'dtbo', 'vendor_boot'},
        'unexpected partition digest')
print('PASS Cezanne Android boot complete, enforcing, boot and dtbo unchanged, vendor_boot', expected_hash)
print('PASS', len(pack.EARLY), 'early and', len(names), 'manifest modules in order, ADSP reservation and BTCVSD PCM')
