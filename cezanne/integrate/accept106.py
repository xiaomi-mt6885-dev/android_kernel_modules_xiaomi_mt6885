#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Read archived test106 evidence. No adb access and no on-device changes."""
import argparse
from hashlib import sha256
from pathlib import Path
import re

import pack
from pack106 import BASE, require

OUT = Path(__file__).resolve().parents[3] / 'out/j10-069'
OLD = OUT / 'all105/device/lk'
IMAGE = OUT / 'all106/v4'
TARGET = '2d0f588ed9152a4b8db1d55123f82225c7d8ed1970f13ef5065a96b72635bed2'
MANIFEST = 'f67e020621b59ea8ba5ec044efaa59e764690dd7cbbdec8c5011e49055cf46e3'
EXPECTED = {
    '/odm/simtray': 'simtray-status',
    '/xiaomi_touch': 'xiaomi-touch',
}
UUID = re.compile(r'^[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}$', re.M)


def partitions(text):
    pairs = re.findall(r'^([a-f0-9]{64})  /dev/block/by-name/(boot|dtbo|vendor_boot)$', text, re.M)
    result = {k: v for v, k in pairs}
    require(len(pairs) == len(result) == 3, 'partition digest count')
    return result


def bindings(text):
    devs, drivers = {}, {}
    lines = text.splitlines()
    require(lines and lines[-1] == 'END', 'missing bus snapshot terminator')
    for line in lines[:-1]:
        link, arrow, dest = line.split()[-3:]
        key, attr = link.rsplit('/', 1)
        require(arrow == '->' and re.fullmatch(r'/sys/bus/(platform|i2c|spi|spmi)/devices/[^/]+', key),
                'malformed link ' + link)
        if attr == 'of_node':
            _, sep, node = dest.partition('/firmware/devicetree/base/')
            require(sep and key not in devs, 'invalid or duplicate DT link ' + key)
            devs[key] = '/' + node
        else:
            require(attr == 'driver' and '/drivers/' in dest and key not in drivers,
                    'invalid or duplicate driver link ' + key)
            drivers[key] = dest.rsplit('/', 1)[1]
    require(drivers.keys() <= devs.keys(), 'orphan driver link')
    return {(devs[key], key, driver) for key, driver in drivers.items()}


def check_boot(before, after, log, live, names):
    expected = [*pack.EARLY, *names]
    require(len(expected) == len(set(expected)) == 125, 'manifest count')
    require(after.splitlines()[:5] == ['cezanne', '1', 'stopped',
            '6.18.39-android17-6-g17b650a4e41b-ab17093686-4k', 'Enforcing'], 'Android boot state')
    old_id, new_id = UUID.findall(before), UUID.findall(after)
    require(len(old_id) == len(new_id) == 1 and old_id != new_id, 'boot IDs')
    old = partitions(before)
    require(old['vendor_boot'] == BASE and old == partitions((OLD/'after.txt').read_text()),
            'unexpected pre-flash partition set')
    require(partitions(after) == {**old, 'vendor_boot': TARGET}, 'unexpected readback')
    rows = re.findall(r'cezanne: module (\S+) rc=(-?\d+)', log)
    require(rows == [(n, '0') for n in expected], 'missing, failed, duplicate or out-of-order module')
    missing = {n.replace('-', '_') for n in expected} - set(live.split())
    require(not missing, f'unloaded modules {sorted(missing)}')
    require(not re.search(r'CFI failure|Kernel panic|BUG: unable to handle|Oops:|Internal error:|'
                          r'Unable to handle kernel|KASAN:|kernel BUG at', log), 'kernel fault')
    require('j10-adsp: 10 shared blocks, 0x9b5800 bytes of 0x9c0000' in log, 'ADSP memory')
    require(re.search(r'^.*BTCVSD.*playback 1 : capture 1$', after, re.M), 'BTCVSD duplex PCM')
    require(re.search(r'cez-gt9896 0-005d: J10 verified, IC=03 01 00 1b file=03 01 00 1b match=1',
                      log), 'GT9896 VID')


def check_drivers(old, new, health, features):
    missing = old - new
    require(not missing, f'lost 105 bindings {sorted(missing)}')
    require(EXPECTED.items() <= {(n, driver) for n, _, driver in new}, 'new driver binding')
    require(re.fullmatch(r'simtray=[01]\ntouch_vendor=2\ntouch_device=char\n?', features),
            'simtray or touch interfaces')
    require(re.search(r'^\s*State:\s+ON$', health, re.M)
            and re.search(r'^Bluetooth crashed 0 times$', health, re.M), 'Bluetooth state')
    cameras = re.findall(r'^Number of camera devices: (\d+)$', health, re.M)
    require(len(cameras) == 1, 'missing camera inventory')
    services = dict(re.findall(r'^\[init\.svc\.([^]]+)\]: \[([^]]+)\]$', health, re.M))
    for name in ('agpsd', 'bluetooth-1-1', 'cameraserver', 'surfaceflinger'):
        require(services.get(name) == 'running', f'{name} not running')
    restarting = {k for k, v in services.items() if v == 'restarting'}
    extra = restarting - {'emdlogger', 'fuelgauged', 'iorapd', 'vpud'}
    require(not extra, f'new service restarts {sorted(extra)}')
    return int(cameras[0]), sorted(restarting)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('capture', type=Path, help='fresh test106 capture directory')
    args = cli.parse_args()

    def read(name):
        return (args.capture / name).read_text()

    require(sha256((IMAGE/'vendor_boot.img').read_bytes()).hexdigest() == TARGET, 'image hash')
    manifest = (IMAGE/'graphics.load').read_bytes()
    require(sha256(manifest).hexdigest() == MANIFEST, 'manifest hash')
    check_boot(read('before.txt'), read('after.txt'), read('boot.log'),
               read('modules.txt'), manifest.decode().split())
    print('PASS 106 boot evidence, image, 125 modules, ADSP, PCM and touch version')
    old, new = bindings((OLD/'links105.txt').read_text()), bindings(read('links106.txt'))
    cameras, restarting = check_drivers(old, new, read('health.txt'), read('features.txt'))
    print('PASS', len(old), 'old links present, additions', sorted(new-old))
    print('CameraService count', cameras, 'restarting services', restarting)
    print('Snapshots only. Physical events, continuous operation and media are untested.')


if __name__ == '__main__':
    main()
