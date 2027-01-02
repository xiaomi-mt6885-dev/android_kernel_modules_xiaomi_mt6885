#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Inventory of J10 nodes, four observed buses and same-name Kconfig options."""
import ast
from collections import Counter, defaultdict
import csv
import gzip
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile
from pack import ramdisk, module

# A string match is a hint only. Subdevices, composite drivers, runtime
# PM, non-DT hardware and nodes consumed by LK all need separate review.
EXCLUDE = re.compile('wlan|wi[-_]?fi|80211', re.I)
SCOPE = re.compile('CONFIG_(?:MTK|MT[0-9]|MT_|XIAOMI|CEZANNE|MI_|NQ|MOTO|IRTX|GOODIX|SND_SOC_MT|NFC|BQ25|BATT_|CHARGER_|RT_|LED.*MT|VIDEO_MEDIATEK|PWM_MT|DRM_MEDIATEK|MALI|REGULATOR_MT|TYPEC|USB_MT|PINCTRL_MT|SPI_MT|I2C_MT|RTC_DRV_MT|AW8|CS35|SND_SOC_CS35)')
NOTES = {
    'mediatek,fm': 'FM transport',
    'mediatek,mt6885-gps': 'L1/L5 transport',
    'mediatek,mtk-btcvsd-snd': 'SCO PCM only',
    'mediatek,camera_eeprom': 'read-only EEPROM',
    'mediatek,mt6885-dvfsp': 'OPP and voltage monitoring',
    'qcom,nq-nci': 'NCI transport, no eSE',
    'mediatek,fsa4480-audioswitch': 'no TCPM audio link in image',
    'mediatek,therm_ctrl': 'manual LVTS only',
    'ti,bq2597x-standalone': 'manual BQ25968 telemetry only',
    'ti,drv8846': 'manual motor, PWM2 wiring required',
    'mediatek,mcupm': 'manual mailbox read only',
    'mediatek-vcu': 'private software queues only',
    'mediatek,adsp_common': 'memory and mailbox only',
    'mediatek,adsp_core_0': 'power and firmware missing',
    'mediatek,adsp_core_1': 'power and firmware missing',
    'mediatek,mt6885-vcodec-dec': 'decoder pending',
    'mediatek,mt6885-vcodec-enc': 'encoder pending',
    'mediatek,mt-cpufreq': 'no active scaling',
    'mediatek,gpufreq': 'no active scaling',
    'mediatek,imgsensor': 'private diagnostics only',
    'mediatek,irtx-pwm': 'IR TX via PWM0',
    'mediatek,mmdvfs_pmqos': 'no active scaling',
    'mediatek,dvfsrc': 'no active scaling',
}


def nodes(path):
    dts = sp.check_output(['dtc', '-q', '-I', 'dtb', '-O', 'dts', path], text=True)
    stack, state, comp = [], {}, {}
    for line in dts.splitlines():
        line = line.strip()
        if line.endswith(' {'):
            stack.append(line[:-2].strip('/'))
        elif line == '};':
            stack.pop()
        elif line.startswith(('compatible = ', 'status = ')):
            key = '/'.join(stack) or '/'
            pieces = re.findall(r'"(?:[^"\\]|\\.)*"', line)
            # LK wrote an unterminated four-byte status on this stock build.
            if line == 'status = <0x6f6b6179>;':
                state[key] = 'okay'
                continue
            if not pieces:
                raise ValueError(f'invalid property {path} {key} {line}')
            values = [part for piece in pieces for part in ast.literal_eval(piece).split('\0') if part]
            if line.startswith('compatible'):
                comp[key] = values
            else:
                state[key] = values[0]
    if stack or 'mediatek,MT6885' not in comp.get('/', []):
        raise ValueError(f'unexpected board or malformed tree {path}')
    result = {}
    for key, values in comp.items():
        if EXCLUDE.search(key + ' ' + ' '.join(values)):
            continue
        status = 'enabled'
        for parent in (Path(key), *Path(key).parents):
            val = state.get(str(parent), 'okay')
            if val not in ('ok', 'okay'):
                status = val if str(parent) == key else 'ancestor-' + val
                break
        result[key] = (status, values)
    return result


def buses(path):
    devs, bound = {}, {}
    lines = path.read_text().splitlines()
    if not lines or lines[-1] != 'END':
        raise ValueError('incomplete bus snapshot')
    for line in lines[:-1]:
        key, _, dest = line.split()[-3:]
        dev, link = key.rsplit('/', 1)
        if link == 'of_node':
            devs[dev] = dest.split('/firmware/devicetree/base', 1)[1]
        elif link == 'driver':
            bound[dev] = dest.rsplit('/', 1)[1]
        else:
            raise ValueError(line)
    if bound.keys() - devs.keys():
        raise ValueError('orphan driver')
    observed = defaultdict(set)
    for dev, path in devs.items():
        observed[path].add(dev[9:].replace('/devices/', ':') + '=' + bound.get(dev, '-'))
    print(len(devs), 'devices including duplicate paths,', len(bound), 'driver links on four buses')
    return observed


def aliases(image):
    files = ramdisk(image.read_bytes())
    names = files['graphics.load'].decode().split()
    matches = defaultdict(set)
    with tempfile.TemporaryDirectory() as temp:
        for name in names:
            ko = Path(temp) / (name + '.ko')
            ko.write_bytes(files[module(name)])
            for alias in sp.check_output(['modinfo', '-F', 'alias', ko], text=True).splitlines():
                if alias.startswith('of:') and 'C' in alias:
                    matches[alias.split('C', 1)[1].removesuffix('C*')].add(name)
    return matches


def config(text):
    return dict(re.findall(r'^(CONFIG_\w+)=([my])$', text, re.M))


def main(stock, cfg, live, links, target, gki, out, links105=None):
    a, b, c = nodes(stock), nodes(live), nodes(target/'merged.dtb')
    seen, ko = buses(links), aliases(target/'vendor_boot.img')
    boot = buses(links105) if links105 else {}
    def bindings(items):
        return {(path, entry) for path, devices in items.items()
                for entry in devices if not entry.endswith('=-')}
    if links105:
        new_links = bindings(boot) - bindings(seen)
        lost_links = bindings(seen) - bindings(boot)
        with (out/'bindings.tsv').open('w') as f:
            f.write('change\tpath\tbus_device=driver\n')
            for kind, diff in [('added', new_links), ('lost', lost_links)]:
                for path, entry in sorted(diff):
                    f.write(f'{kind}\t{path}\t{entry}\n')
        print(len(new_links), 'newly observed links,', len(lost_links), 'lost')
    counts = Counter()
    with (out/'coverage.tsv').open('w') as f:
        writer = csv.writer(f, delimiter='\t', lineterminator='\n')
        writer.writerow(['path', '414_status', '414_compat', '104_status', '104_compat',
                         '104_bus_device=driver', '105_status', '105_compat', '105_of_alias', '105_bus_device=driver', 'scope'])
        for path in sorted(a.keys() | b.keys() | c.keys()):
            old, running, new = [d.get(path, ('absent', [])) for d in (a, b, c)]
            obs = sorted(seen.get(path, []))
            mods = sorted(set().union(*(ko[name] for name in new[1])))
            notes = sorted({NOTES[name] for name in old[1] + new[1] if name in NOTES})
            flat = lambda x: [x[0], '|'.join(x[1])]
            writer.writerow([path, *flat(old), *flat(running), '|'.join(obs),
                             *flat(new), '|'.join(mods), '|'.join(sorted(boot.get(path, []))), '|'.join(notes)])
            if old[0] == 'enabled':
                if any(not entry.endswith('=-') for entry in obs):
                    counts['driver link'] += 1
                elif obs:
                    counts['no driver link'] += 1
                else:
                    counts['no observation'] += 1
    print(sum(counts.values()), 'enabled stock paths excluding WLAN vs 104', dict(counts))
    tables = [config(gzip.decompress(cfg.read_bytes()).decode())]
    tables += [config((gki / sub / '.config').read_text()) for sub in ('out', 'out-vendor')]
    keys = [k for k in sorted(tables[0]) if SCOPE.match(k) and not EXCLUDE.search(k)]
    with (out/'config.tsv').open('w') as f:
        f.write('symbol\tstock414\tgki618\tvendor_build618\n')
        for k in keys:
            f.write('\t'.join([k] + [d.get(k, '-') for d in tables]) + '\n')
    print(len(keys), 'selected stock symbols, not a driver count')


if __name__ == '__main__':
    main(*map(Path, sys.argv[1:]))
