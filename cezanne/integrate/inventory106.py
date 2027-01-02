#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Offline Cezanne inventory. Only reads local backups and evidence."""
import argparse
from collections import Counter, defaultdict
import csv
import gzip
from hashlib import sha256
import io
from pathlib import Path
import re
import struct
import zlib

ROOT = Path(__file__).resolve().parents[3]
P = ROOT / 'out/j10-069/all105'
O = P.parent / 'all106'
V = O / 'v4'
SKIP = re.compile(r'wlan|wi[-_]?fi|80211', re.I)
GENERIC = {'syscon', 'simple-bus', 'simple-mfd'}
EARLY = ('mtk_wdt', 'cezanne-early', 'rpmb-mtk-core', 'ufs-mt6885',
         'phy-mtk-tphy', 'mtu3', 'isee')


def check(ok, msg):
    if not ok:
        raise ValueError(msg)


def join(xs):
    return '|'.join(map(str, xs))


def tsv(header, rows):
    stream = io.StringIO()
    writer = csv.writer(stream, delimiter='\t', lineterminator='\n')
    writer.writerow(header.split())
    writer.writerows(rows)
    return stream.getvalue()


def table(path):
    return list(csv.DictReader(path.read_text().splitlines(), delimiter='\t'))


def tree(path):
    # Parse FDT_BEGIN_NODE/END_NODE/PROP/NOP/END, including nodes without compatible.
    data = path.read_bytes()
    magic, size, pos, strings = struct.unpack_from('>4I', data)
    check(magic == 0xd00dfeed and size <= len(data), path)
    stack, nodes = [], {}
    while pos < size:
        tag, = struct.unpack_from('>I', data, pos)
        pos += 4
        if tag == 1:
            end = data.index(0, pos)
            node = (stack[-1].rstrip('/') if stack else '') + '/' + data[pos:end].decode()
            check(node not in nodes, node)
            stack.append(node)
            nodes[node] = {}
            pos = (end + 4) & ~3
        elif tag == 2:
            stack.pop()
        elif tag == 3:
            length, start = struct.unpack_from('>II', data, pos)
            pos += 8
            key = data[strings + start:data.index(0, strings + start)].decode()
            if key in {'status', 'compatible'}:
                nodes[stack[-1]][key] = data[pos:pos+length].decode().strip('\0').split('\0')
            pos = (pos + length + 3) & ~3
        elif tag == 9:
            break
        else:
            check(tag == 4, tag)
    check(tag == 9 and not stack and 'mediatek,MT6885' in nodes['/']['compatible'], path)
    result = {}
    for node, props in nodes.items():
        comp = props.get('compatible', [])
        if SKIP.search(node + ' ' + join(comp)):
            continue
        status = 'enabled'
        for ancestor in (Path(node), *Path(node).parents):
            value = nodes[str(ancestor)].get('status', ['okay'])[0]
            if value not in ('ok', 'okay'):
                status = ('' if str(ancestor) == node else 'ancestor-') + value
                break
        result[node] = status, comp
    return result


def snapshot():
    raw = (P / 'device/lk/links105.txt').read_text().splitlines()
    check(raw[-1] == 'END', 'truncated 105 bus links')
    devices, drivers = {}, {}
    for i, line in enumerate(raw[:-1], 1):
        key, arrow, dest = line.split()[-3:]
        dev, field = key.rsplit('/', 1)
        check(arrow == '->' and field in {'of_node', 'driver'}, line)
        store = devices if field == 'of_node' else drivers
        check(dev not in store, line)
        store[dev] = (dest, i)
    check(drivers.keys() <= devices.keys(), 'orphan driver')
    result = defaultdict(list)
    for dev, (dest, i) in devices.items():
        path = dest.split('/firmware/devicetree/base', 1)[1]
        driver, j = drivers.get(dev, ('-', '-'))
        entry = dev.removeprefix('/sys/bus/').replace('/devices/', ':') + '=' + driver.split('/')[-1]
        result[path].append((entry, f'{i}/{j}'))
    return {p: (join(x[0] for x in sorted(v)), join(x[1] for x in sorted(v))) for p, v in result.items()}


def image414():
    b = (ROOT / 'backups/boot.img').read_bytes()
    check(b[:8] == b'ANDROID!' and struct.unpack_from('<I', b, 40)[0] == 2, 'boot header')
    page = struct.unpack_from('<I', b, 36)[0]
    image = zlib.decompress(b[page:page + struct.unpack_from('<I', b, 8)[0]], wbits=31)
    embedded = image.split(b'IKCFG_ST', 1)[1].split(b'IKCFG_ED', 1)[0]
    check(gzip.decompress(embedded) == gzip.decompress((ROOT / 'backups/config.gz').read_bytes()), 'IKCONFIG')
    version = re.search(rb'Linux version (4\.14\.[^ ]+)', image).group(1).decode()
    return image, version


def fields(data, keys):
    # of_device_id: 32-byte name, 32-byte type, 128-byte compatible, 8-byte data.
    hits = defaultdict(list)
    for m in re.finditer(rb'\x00{64}([\x20-\x7e]{1,127})\x00', data):
        offset = m.start(1)
        if offset % 8 or m[1] not in keys:
            continue
        if data[offset:offset+128] == m[1].ljust(128, b'\0'):
            hits[m[1].decode()].append(hex(offset))
    return hits


def modules(base):
    digests = {file: digest for digest, file in map(str.split, (base / 'SHA256SUMS').read_text().splitlines())}
    def verified(name):
        data = (base / name).read_bytes()
        check(sha256(data).hexdigest() == digests[name], base / name)
        return data
    verified('merged.dtb')
    b = verified('vendor_boot.img')
    check(b[:8] == b'VNDRBOOT' and struct.unpack_from('<II', b, 8) == (4, 4096), base)
    rd = gzip.decompress(b[4096:4096+struct.unpack_from('<I', b, 24)[0]])
    pos, files = 0, {}
    while True:
        h = rd[pos:pos+110]
        check(h[:6] == b'070701', 'newc')
        size, n = int(h[54:62], 16), int(h[94:102], 16)
        name = rd[pos+110:pos+109+n].decode()
        if name == 'TRAILER!!!':
            break
        start = (pos + 110 + n + 3) & ~3
        pos = (start + size + 3) & ~3
        if name == 'graphics.load' or name.startswith('lib/modules/') and name.endswith('.ko') and not SKIP.search(name):
            check(name not in files and start + size <= len(rd), name)
            files[name] = rd[start:start+size]
    check(files.pop('graphics.load') == verified('graphics.load'), base)
    manifest = verified('graphics.load').decode().split()
    order = {k: i for i, k in enumerate(manifest, 1) if not SKIP.search(k)}
    check(len(manifest) == len(set(manifest)) and not set(EARLY) & order.keys(), 'load order')
    expected = {f'lib/modules/{name}.ko' for name in (*EARLY, *order)}
    check(files.keys() == expected, expected ^ files.keys())
    return {k: (order.get(k, 'early'), files[f'lib/modules/{k}.ko']) for k in (*EARLY, *order)}


def aliases(data):
    check(data[:6] == b'\x7fELF\x02\x01', 'ELF64 LE')
    off, = struct.unpack_from('<Q', data, 40)
    size, count, index = struct.unpack_from('<HHH', data, 58)
    def section(i):
        start, length = struct.unpack_from('<QQ', data, off + i*size + 24)
        return data[start:start+length]
    names = section(index)
    for i in range(count):
        n, = struct.unpack_from('<I', data, off + i*size)
        if names[n:n+9] == b'.modinfo\0':
            return sorted({s.decode().split('C', 1)[1].removesuffix('C*') for s in section(i).split(b'\0')
                           if s.startswith(b'alias=of:N*T*C') and not SKIP.search(s.decode())})
    raise ValueError('missing modinfo')


def reason(path, comp):
    if path == '/' or path.startswith(('/cpus/', '/reserved-memory/', '/firmware/android')):
        return 'board_cpu_memory_firmware'
    if comp[0] in {'fixed-clock', 'arm,gic-v3', 'arm,armv8-timer', 'mediatek,idle-state'}:
        return 'clock_irq_timer_idle'
    return ''


def inventory():
    stock = tree(ROOT / 'backups/live.dtb')
    target = tree(V / 'merged.dtb')
    check((V / 'merged.dtb').read_bytes() == (P / 'sco-lk/merged.dtb').read_bytes(), 'DT drift')
    links = snapshot()
    src = table(P / 'coverage.tsv')
    coverage = {r['path']: (i, r) for i, r in enumerate(src, 2)}
    check(len(coverage) == len(src), 'duplicate path')
    enabled = {p: c for p, (s, c) in stock.items() if s == 'enabled'}
    check({p for p, c in enabled.items() if c} == {p for p, (_, r) in coverage.items() if r['414_status'] == 'enabled'}, 'coverage scope')
    keys = {k.encode() for _, c in (*stock.values(), *target.values()) for k in c}
    image, version = image414()
    of = fields(image, keys)
    old = modules(P / 'sco-lk')
    current = modules(V)
    check(old.keys() <= current.keys(), 'unexpected module removal')
    modrows, alias, ko_of, changes = [], defaultdict(list), defaultdict(list), {}
    for name, (order, ko) in current.items():
        diff = 'new' if name not in old else ('same' if old[name][1] == ko else 'changed')
        changes[name] = diff
        aliases106, hits = aliases(ko), fields(ko, keys)
        for c in aliases106:
            alias[c].append(name)
        for c in hits:
            ko_of[c].append(name)
        modrows.append([name, order, diff, sha256(ko).hexdigest(), join(aliases106),
                        join(k + '@' + ','.join(hits[k]) for k in sorted(hits))])
    results, no_compat, review = [], [], defaultdict(list)
    counts, obs = Counter(), Counter()
    for path, comp in sorted(enabled.items()):
        state, new = target.get(path, ('absent', []))
        bus, refs = links.get(path, ('', ''))
        if not comp:
            no_compat.append([path, state, join(new), bus, refs])
            continue
        n, row = coverage[path]
        check(row['414_compat'] == join(comp) and row['105_compat'] == join(new)
              and row['105_status'] == (state if new else 'absent') and row['105_bus_device=driver'] == bus, path)
        bound = any(not item.endswith('=-') for item in bus.split('|') if item)
        seen = 'bound' if bound else ('unbound' if bus else 'unobserved')
        obs[seen] += 1
        matches = [k for k in comp if k in of]
        hit = join(k + '@' + ','.join(of[k]) for k in matches)
        candidates = sorted({m for k in new if k not in GENERIC for m in alias[k]})
        tables = sorted({m for k in new if k not in GENERIC for m in ko_of[k]} - set(candidates))
        delta = join(m + '=' + changes[m] for m in candidates + tables)
        resource = reason(path, comp)
        if bound:
            group = 'bound105'
        elif resource:
            group = 'resource'
        elif state != 'enabled' or not new:
            group = 'review_dt'
        elif candidates or tables:
            group = 'candidate106'
        elif not bus:
            group = 'review_bus'
        elif set(matches) - GENERIC:
            group = 'unbound105_of414'
        else:
            group = 'review_no_of'
        counts[group] += 1
        results.append([path, n, join(comp), hit, state, join(new), bus, refs, seen, row['105_of_alias'],
                        join(candidates), join(tables), delta, group, resource, row['scope']])
        if group not in ('bound105', 'resource'):
            # Prefer the first matching stock compatible. Multiple SMI ports
            # can all resolve to one controller match table.
            key = next((k for k in matches if k not in GENERIC), comp[0])
            review[key].append((path, group, delta))
    fixtures = table(O / 'gaps.tsv')
    by_path = {r[0]: r for r in results}
    for r in fixtures:
        target_row = by_path[r['dt_path']]
        check(target_row[13] == 'unbound105_of414' and r['image414_compat_offset'] in of[r['compatible']], r['target'])
    check(len(fixtures) == 12 and len(results) == 742 and len(enabled) == len(results) + len(no_compat), 'baseline')
    for path, name in [('/odm/simtray', 'j10-simtray'), ('/xiaomi_touch', 'j10-touchfeature')]:
        check(by_path[path][13] == 'candidate106' and name + '=new' in by_path[path][12], path)
    check(by_path['/adsp_core1@10850000'][13] == 'unbound105_of414', 'core1')
    grouped = [[k, len(vals), join(sorted({v[1] for v in vals})), join(sorted({v[2] for v in vals if v[2]})),
                join(v[0] for v in vals)] for k, vals in sorted(review.items())]
    check(sum(r[1] for r in grouped) + counts['bound105'] + counts['resource'] == len(results), 'review count')
    outputs = {
        'inventory.tsv': tsv('path coverage_line compatible414 image414_fields dt105_106 compatible105_106 bus105 links105_of_driver_lines observed105 manifest_alias105 alias106 table_only106 ko_changes class resource_type scope105', results),
        'inventory-review.tsv': tsv('review_key414 path_count classes ko_changes paths', grouped),
        'inventory-modules.tsv': tsv('module load_line change_from105 sha256 of_aliases dt_matching_fields', modrows),
        'inventory-no-compat.tsv': tsv('path dt105_106 compatible105_106 bus105 links105_of_driver_lines', no_compat),
    }
    print(version, len(enabled), len(results), len(no_compat), dict(obs), dict(counts), len(grouped), Counter(changes.values()))
    outputs['inventory.md'] = f"""# J10 非 Wi-Fi 设备树核对

离线基线为 {version}、test105 sco-lk 实机总线快照和 test106 v4 候选镜像。4.14 实机设备树中有 {len(enabled)} 条启用路径，{len(results)} 条含 compatible。另有 {len(no_compat)} 条没有 compatible，见 inventory-no-compat.tsv，不据此判断是否缺驱动。

105 的 platform、i2c、spi、spmi 快照中，{obs['bound']} 条路径至少有一个 driver 链接，{obs['unbound']} 条有设备无绑定，{obs['unobserved']} 条未观测。以下依次归类，按路径计数。

| 类别 | 路径数 | 证据与局限 |
|---|---:|---|
| bound105 | {counts['bound105']} | 105 有绑定。功能限制可查 scope105，绑定本身不能证明功能正常 |
| resource | {counts['resource']} | 板级、CPU、预留内存、固件描述、固定时钟、GIC、定时器等另列 |
| review_dt | {counts['review_dt']} | 合并树缺同路径、无 compatible 或未启用，先核实节点改名、迁移及 LK 修订 |
| candidate106 | {counts['candidate106']} | 106 启用节点有模块别名或 OF 字段线索，仍须验证实际绑定 |
| review_bus | {counts['review_bus']} | 四总线未观测，且无上述模块线索 |
| unbound105_of414 | {counts['unbound105_of414']} | 105 有设备无绑定，4.14 Image 存在非通用 OF 字段，106 没找到对应模块匹配线索 |
| review_no_of | {counts['review_no_of']} | 105 有设备无绑定，缺非通用 OF 字段证据 |

inventory.tsv 列出每条含 compatible 的路径。coverage_line 对应 all105/coverage.tsv，links105_of_driver_lines 对应 all105/device/lk/links105.txt 的 of_node/driver 行号，缺失用短横线标记。image414_fields 为解压后 Image 字段偏移。检查 8 字节对齐、前 64 字节为零和 128 字节字段零填充。该方法可能遗漏带 name/type 的匹配项，也可能匹配相似数据。未取得同口径的 4.14 总线快照，不能推定旧驱动探测成功。

inventory-review.tsv 按首个命中的非通用 4.14 compatible 合并，未命中采用首个 compatible。共 {len(grouped)} 个待核对分组，保留所有原路径。SMI 端口等可共用匹配表，算法、策略、寄存器资源、父驱动代管、内建驱动和跨路径替代均可能影响结果。这些数字不能作为缺少驱动的数量。已查到旧版探测源码的 12 项精选工作另见 gaps.tsv，包含在总表内。

inventory-modules.tsv 覆盖两版 vendor_boot 的 graphics.load 和 7 个早期模块，排除专用无线局域网项。仅统计 lib/modules 下的模块。106 相对 105 有 {list(changes.values()).count('new')} 个新增、{list(changes.values()).count('changed')} 个内容变化。候选中 simtray、xiaomi_touch 是新增别名，ged 和面板别名原有。显示 PWM 与 imgsensor 只有模块内 OF 字段线索。alias106 为 .modinfo 中通用名称及类型的 OF 别名精确匹配，table_only106 仅指 KO 内 OF 字段布局相符。KO 偏移相对于对应文件。所有候选均未据此计为实机通过。

在 /home/lei/cezanne 运行 python3 -B modules/cezanne/integrate/inventory106.py --check 逐字节复核，省略 --check 重新生成。只依赖 Python 标准库和本机取证文件。自检覆盖 4.14 内嵌配置、两版镜像和清单摘要、合并 DTB 一致性、原始总线记录、精选表的字段偏移及两个新增候选。
"""
    return outputs


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--check', action='store_true', help='verify without writing')
    args = cli.parse_args()
    for name, text in inventory().items():
        if args.check:
            check((O / name).read_bytes() == text.encode(), name + ' is stale')
        else:
            (O / name).write_bytes(text.encode())
    print('PASS')
