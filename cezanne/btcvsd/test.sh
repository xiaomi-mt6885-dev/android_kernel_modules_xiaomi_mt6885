#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
o=$(realpath "${BTCVSD_OUT:-../../../out/j10-069/all105/btcvsd}")
dt=${1:-../../../out/j10-069/all105/read104.dtb}
n=/mtk-btcvsd-snd@18830000
test "$(fdtget -t s "$dt" "$n" compatible)" = "mediatek,mtk-btcvsd-snd"
test "$(fdtget -t x "$dt" "$n" reg)" = '0 18830000 0 2000 0 18840000 0 20000'
test "$(fdtget -t x "$dt" "$n" interrupts)" = '0 175 4'
test "$(fdtget -t x "$dt" "$n" mediatek,offset)" = 'f00 800 140 144 148'
test "$(fdtget -t x "$dt" "$n" disable_write_silence)" = '1'
cmp j10-sco.h "$o/build/platform/j10-sco.h"
p="$o/build/platform/mtk-btcvsd.c"
q="$o/build/sound/soc/mediatek/mt6885/mt6885-mt6359p.c"
python3 - "$p" "$q" "$o" <<'PY'
import re,sys
from pathlib import Path
p,q,o=map(Path,sys.argv[1:])
platform=p.read_text()
machine=q.read_text()
baseline=Path('../../kernel_device_modules-6.12/sound/soc/mediatek/mt6885/mt6885-mt6359p.c').read_text()
def links(source):
    section=source.split('static struct snd_soc_dai_link mt6885_mt6359p_dai_links[] = {')[1].split('};')[0]
    return re.findall(r'SND_SOC_DAILINK_REG\((\w+)\)',section)
assert links(machine)==[i for i in links(baseline) if i!='btcvsd']+['btcvsd']
assert machine.index('card->num_links = ARRAY_SIZE') < machine.index('ret = mtk_spk_update_info') < machine.index('ret = mt6885_mt6359p_configure_cs35l41') < machine.index('card->num_links++') < machine.index('ret = devm_snd_soc_register_card')
stock=Path('../../../stock/sound/soc/mediatek/common/mtk-btcvsd.c').read_text()
def controls(source):
    return re.findall(r'"(BTCVSD [^"]+)"',source.split('mtk_btcvsd_snd_controls[] = {')[1].split('};')[0])
assert len(controls(stock)) == 10 and controls(stock)==controls(platform)
assert 'IRQF_NO_AUTOEN' in platform and 'IRQF_TRIGGER_LOW' not in platform
a=platform.index('#define BTCVSD_SND_NAME')
b=platform.index('static void get_tx_time_stamp')
c=platform.index('static int mtk_btcvsd_read_from_bt')
d=platform.index('static int wait_for_bt_irq')
(o/'host-irq.h').write_text(platform[a:b]+platform[c:d])
print('J10 DT, original links, optional trailing BTCVSD, 10 mixer controls OK')
PY
for cc in gcc clang; do
  "$cc" -std=gnu11 -O2 -Wall -Werror -fno-strict-aliasing -fsanitize=undefined \
    -fno-sanitize-recover=all -I"$o" -I. test.c -o "$o/host-$cc"
  "$o/host-$cc"
done
(cd "$o"; sha256sum -c SHA256SUMS)
