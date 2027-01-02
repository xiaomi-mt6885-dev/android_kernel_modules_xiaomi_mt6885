#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Only exercise the offline parser, never create or save device evidence."""
from accept106 import OLD, IMAGE, BASE, TARGET, UUID, bindings, check_boot, check_drivers, pack

rejected = 0


def reject(fn, *args):
    global rejected
    try:
        fn(*args)
    except ValueError:
        rejected += 1
    else:
        raise AssertionError('accepted invalid input')


before = (OLD/'after.txt').read_text()
original = (OLD/'boot.log').read_text()
names = (IMAGE/'graphics.load').read_text().split()
live = (OLD/'modules.txt').read_text()
reject(check_boot, before, before, original, live, names)
# In-memory fixtures for the new manifest only. These are NOT phone results.
after = UUID.sub('00000000-0000-4000-8000-000000000000', before.replace(BASE, TARGET))
log = '\n'.join([*(f'cezanne: module {n} rc=0' for n in (*pack.EARLY, *names)),
                 *(line for line in original.splitlines() if 'J10 verified' in line or
                   'j10-adsp: 10 shared blocks' in line)])
live += '\nj10_simtray\nj10_touchfeature\n'
check_boot(before, after, log, live, names)
for wrong in (before, before.replace(BASE, TARGET), after.replace(TARGET, BASE),
              after.replace('Enforcing', 'Permissive'), after.replace('stopped', 'running'),
              after.replace('BTCVSD', 'unknown'), after.replace('cezanne', 'other'),
              after.replace('24255d31', 'deadbeef'), after.replace('8594f92a', 'deadbeef')):
    reject(check_boot, before, wrong, log, live, names)
for bad in (log.replace('rc=0', 'rc=-19', 1), log.replace('match=1', 'match=0'),
            log.replace('0x9c0000', '0x0'), log + '\nKernel panic', log + '\nCFI failure',
            log + '\ncezanne: module j10-touchfeature rc=0', original):
    reject(check_boot, before, after, bad, live, names)
for name in (*pack.EARLY, *names):
    reject(check_boot, before, after, log,
           ' '.join(n for n in live.split() if n != name.replace('-', '_')), names)

links = (OLD/'links105.txt').read_text()
old = bindings(links)
assert len(old) == 126
reject(bindings, links.removesuffix('END\n').removesuffix('END'))
extra = ''.join(f'/sys/bus/platform/devices/{dev}/driver -> ../../../bus/platform/drivers/{driver}\n'
                for dev, driver in [('odm:simtray', 'simtray-status'), ('xiaomi_touch', 'xiaomi-touch')])
new = bindings(links.replace('END\n', extra + 'END\n'))
health = (OLD/'health.txt').read_text()
features = 'simtray=0\ntouch_vendor=2\ntouch_device=char\n'
assert check_drivers(old, new, health, features) == (0, ['emdlogger', 'fuelgauged', 'iorapd', 'vpud'])
check_drivers(old, new, health, features.replace('simtray=0', 'simtray=1'))
for link in new:
    reject(check_drivers, old, new - {link}, health, features)
for bad in ('', features.replace('=0', '=2'), features.replace('=2', '=0'), features.replace('char', 'file')):
    reject(check_drivers, old, new, health, bad)
for bad in ('', health.replace(' ON', ' OFF'), health.replace('crashed 0', 'crashed 1'),
            health + '\n[init.svc.audio]: [restarting]\n', health.replace('running', 'stopped')):
    reject(check_drivers, old, new, bad, features)
print('PASS parser simulation only,', rejected, 'rejected inputs. No 106 device capture used.')
