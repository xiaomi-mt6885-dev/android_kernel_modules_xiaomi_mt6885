#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Regenerate the J10 105 gap shortlist from local files. No device access."""
import argparse
import csv
import gzip
import io
from pathlib import Path
import re
import struct
import subprocess
import zlib

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'out/j10-069/all106'
PREV = OUT.parent / 'all105'
MTK = 'misc/mediatek/'
TH = MTK + 'thermal/'
MEDIA = 'media/platform/'

# One selected driver per row. The two ADSP cores share one probe callback and are grouped.
# Each source is checked for the OF table and the matching .probe callback.
ROWS = [
    ('LVTS', '/therm_ctrl@1100b000', 'THERMAL', TH + 'mt6885/src/mtk_lvts_tc.c',
     'tscpu_thermal_probe', '只有手动读取候选，板温节点不能替代晶片温度',
     '确认时钟持有者和校准数据，逐组核验采样有效位及休眠恢复，温控策略单独验收',
     TH + 'common/thermal_zones/mtk_ts_cpu_noBank.c'),
    ('MT6315', '/mt6315_them_intr', 'THERMAL REGULATOR_MT6315',
     TH + 'mt6885/src/mtk_ti_6315.c', 'tpmic6315_intr_probe', '缺两颗 MT6315 的高低温 IRQ 处理',
     '核实 SPMI 中断域及索引 0/1/3/4，模拟告警和恢复交替，先核对中断归属'),
    ('MCUPM v1', '/mcupm@10300000', 'MTK_TINYSYS_MCUPM_SUPPORT',
     MTK + 'mcupm/v1/mcupm_driver.c', 'mcupm_device_probe', '105 有 DVFSP 监测，MCUPM 仅有离线只读候选',
     '先核对五个邮箱与 IRQ，再验 AP 握手及回包，CPU 调频与 MCDI 分开验证'),
    ('SSPM v2', '/sspm@10400000', 'MTK_TINYSYS_SSPM_SUPPORT',
     MTK + 'sspm/v2/sspm_helper.c', 'sspm_device_probe', '有预留内存，未见此平台驱动绑定',
     '核对 LK 分配、邮箱和中断归属，先验证握手与恢复时序，再接入依赖服务'),
    ('DVFSRC v3', '/dvfsrc@10012000', 'MACH_MT6885 PM_DEVFREQ',
     'devfreq/helio-dvfsrc-v3/helio-dvfsrc-qos.c', 'helio_dvfsrc_probe',
     '离线整理了 VCORE 和 DDR 约束，缺调压控制器',
     '核对 VCORE 电源映射与 DDR 档位，离线验证请求仲裁、超时和回退，禁止靠静态 OPP 推定电压可用'),
    ('MMDVFS', '/mmdvfs_pmqos', 'MACH_MT6885 MTK_QOS_V2',
     MTK + 'mmdvfs/mmdvfs_pmqos.c', 'mmdvfs_probe', '离线有逻辑 OPP 端点，缺多媒体动态调频',
     '先补 DVFSRC 再核对 TOPCKGEN 父时钟，验证并发投票、释放及错误回退'),
    ('BQ25968', '/i2c9@11CB1000/bq2597x-standalone@66', 'MTK_CHARGER_CEZANNE BQ2597X_CHARGE_PUMP',
     'power/supply/ti_cezanne/bq2597x_charger.c', 'bq2597x_charger_probe', '105 保留 PD096，充电泵只有离线遥测候选',
     '先验芯片身份、ADC 与告警读取，对照温度和故障保护，暂不启泵或提功率'),
    ('ACCDET', '/accdet', 'MTK_ACCDET MTK_PMIC_CHIP_MT6359P',
     MTK + 'accdet/accdet_drv.c', 'accdet_probe', 'FSA4480 已识别，MT6359P ACCDET 未绑定',
     '核对 PMIC 子设备与原独立节点，避免重复上报，再验插拔、耳机分型、麦克风及按键'),
    ('ADSP', '/adsp_core0@10820000', 'MTK_AUDIODSP_SUPPORT',
     MTK + 'adsp/mt6885/adsp_platform_driver.c', 'adsp_core_drv_probe', '105 已有共享内存与 IPI，双核平台驱动仍缺',
     '按核核对寄存器、时钟和中断，先验固件就绪与收发，再接 DMA 和音频 HAL'),
    ('VCU', '/vcu@16000000', 'VIDEO_MEDIATEK_VCU', MEDIA + 'mtk-vcu/mtk_vcu.c',
     'mtk_vcu_probe', '已有私有软件队列，缺实际 vpud 通道',
     '对照原版字符设备 ABI，验证守护进程握手、双队列回包、超时及重启清理'),
    ('VDEC', '/vdec@16000000', 'VIDEO_MEDIATEK_VCODEC', MEDIA + 'mtk-vcodec/mtk_vcodec_dec_drv.c',
     'mtk_vcodec_dec_probe', '解码电源域、DMA 及硬件解码队列未验',
     '先补 VCU、VDEC 供电、时钟和 IOMMU 端口，再用已知码流验证输出帧与错误恢复'),
    ('VENC', '/venc@17000000', 'VIDEO_MEDIATEK_VCODEC', MEDIA + 'mtk-vcodec/mtk_vcodec_enc_drv.c',
     'mtk_vcodec_enc_probe', '缺编码电源域、LARB7/8 及真实编码队列',
     '核实两路 LARB 和 IOMMU 端口后再接 VCU 与 DMA，以可回解的测试帧验收'),
]


def check(cond, msg):
    if not cond:
        raise ValueError(msg)


def dt_prop(dtb, node, name, default=None):
    args = ['fdtget', '-ts']
    if default is not None:
        args.extend(['-d', default])
    return subprocess.check_output(args + [dtb, node, name], text=True).strip()


def locate(path, regex):
    lines = (ROOT / path).read_text(errors='replace').splitlines()
    for i, line in enumerate(lines, 1):
        hit = re.search(regex, line)
        if hit:
            return f'{path}:{i}', hit
    raise ValueError(f'No {regex} in {path}')


def read_image():
    b = (ROOT / 'backups/boot.img').read_bytes()
    check(b[:8] == b'ANDROID!' and struct.unpack_from('<I', b, 40)[0] == 2, 'boot v2')
    page = struct.unpack_from('<I', b, 36)[0]
    size = struct.unpack_from('<I', b, 8)[0]
    image = zlib.decompress(b[page:page + size], wbits=31)
    version = re.search(rb'Linux version (4\.14\.[^ ]+)', image).group(1).decode()
    config = gzip.decompress((ROOT / 'backups/config.gz').read_bytes())
    embedded = image.split(b'IKCFG_ST', 1)[1].split(b'IKCFG_ED', 1)[0]
    check(gzip.decompress(embedded) == config, '4.14 embedded config mismatch')
    return image, version, set(config.decode().splitlines())


def build():
    image, version, cfg = read_image()
    with (PREV / 'coverage.tsv').open() as f:
        entries = {row['path']: (n, row) for n, row in enumerate(csv.DictReader(f, delimiter='\t'), 2)}
    with (PREV / 'config.tsv').open() as f:
        config105 = {row['symbol']: row['stock414'] for row in csv.DictReader(f, delimiter='\t')}
    raw = (PREV / 'device/lk/links105.txt').read_text().splitlines()
    check(raw[-1] == 'END', 'truncated links')
    links = {}
    for n, line in enumerate(raw[:-1], 1):
        link, arrow, target = line.split()[-3:]
        check(arrow == '->' and link not in links, link)
        links[link] = (n, target)
    stream = io.StringIO()
    writer = csv.writer(stream, delimiter='\t', lineterminator='\n')
    writer.writerow(['target', 'dt_path', 'compatible', 'coverage_line', 'bus105', 'links105_line',
                     'config414', 'image414_compat_offset', 'stock_match', 'stock_probe',
                     'callback', 'status105', 'next_check'])
    adsp = next(r for r in ROWS if r[0] == 'ADSP')
    # Verify the sibling device as well. The exported ADSP line names core 0.
    sibling = ('ADSP1', '/adsp_core1@10850000', *adsp[2:])
    for label, path, symbols, src, probe, status, todo, *alt in [*ROWS, sibling]:
        n, row = entries[path]
        compat = row['414_compat']
        check(row['414_status'] == row['105_status'] == 'enabled', path)
        check(compat == row['105_compat'] and '|' not in compat, compat)
        for dt in (ROOT / 'backups/live.dtb', PREV / 'sco-lk/merged.dtb'):
            check(dt_prop(dt, path, 'compatible') == compat, path)
            for p in (Path(path), *Path(path).parents):
                check(dt_prop(dt, str(p), 'status', 'okay') in ('ok', 'okay'), path)
        found = row['105_bus_device=driver']
        bus, dev = re.fullmatch(r'(platform|i2c):([^|=]+)=-', found).groups()
        base = f'/sys/bus/{bus}/devices/{dev}'
        link_line, dest = links[base + '/of_node']
        check(dest.endswith('/firmware/devicetree/base' + path) and base + '/driver' not in links, base)
        config = ['CONFIG_' + x + '=y' for x in symbols.split()]
        check(set(config) <= cfg, config)
        for key in symbols.split():
            check(config105.get('CONFIG_' + key, 'y') == 'y', key)
        # of_device_id contains 32-byte name, 32-byte type, 128-byte compatible.
        blob = bytes(64) + compat.encode().ljust(128, b'\0')
        pos = image.find(blob)
        check(pos >= 0 and pos % 8 == 0, f'No aligned compatible field for {compat}')
        source = 'stock/drivers/' + src
        dest = 'stock/drivers/' + (alt[0] if alt else src)
        match, _ = locate(source, r'\.compatible\s*=\s*"' + re.escape(compat) + '"')
        callback, _ = locate(dest, r'\.probe\s*=\s*' + probe + r'\s*,')
        text = (ROOT / source).read_text(errors='replace')
        table = re.findall(r'struct of_device_id\s+(\w+)\s*\[', text[:text.index('"' + compat + '"')])[-1]
        locate(dest, r'\.of_match_table\s*=\s*' + table + r'\b')
        if label == 'ADSP1':
            check(text.count('.probe = adsp_core_drv_probe,') == 2, 'ADSP core probes')
            check(text.count('.of_match_table = adsp_of_ids,') == 2, 'ADSP core tables')
            continue
        writer.writerow([label, path, compat, n, found, link_line, ' '.join(config), hex(pos + 64),
                         match, callback, probe, status, todo])
    return stream.getvalue(), version


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('--check', action='store_true', help='Verify without writing')
    args = cli.parse_args()
    tsv, version = build()
    output = OUT / 'gaps.tsv'
    if args.check:
        check(output.read_text() == tsv, 'gaps.tsv is stale')
    else:
        output.write_text(tsv)
    print(f'PASS {version}, {len(ROWS)} curated unbound targets, embedded config, '
          'compatible fields, DT pairs, OF tables, probes and 105 bus evidence')
