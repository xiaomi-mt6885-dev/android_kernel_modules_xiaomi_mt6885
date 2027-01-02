#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
o=$(realpath "${TYPEC_AUDIO_OUT:-../../../out/j10-069/all106/typec-audio}")
g=${GKI:-$HOME/cannon/gki-6.18.39}
base=$(realpath "${TYPEC_AUDIO_BASE:-../../../out/j10-069/all105/combined}")
python3 - "$o" "$g" "$base" <<'PY'
from pathlib import Path
import sys
o,g,base=map(Path, sys.argv[1:])
old=(base/'graphics.load').read_text().splitlines()
new=(o/'graphics.load').read_text().splitlines()
assert new.index('j10-fsa4480') + 1 == new.index('j10-tcpm')
assert old.count('j10-fsa4480') == new.count('j10-fsa4480') == 1
old.remove('j10-fsa4480')
new.remove('j10-fsa4480')
assert old == new
driver=(o/'build/j10-fsa4480.c').read_text()
tc=(g/'common/include/linux/usb/tcpci.h').read_text()
cc=tc.index('static inline enum typec_cc_status tcpci_to_typec_cc')
a=driver.index('#define FSA_ID')
b=driver.index('static ssize_t switch_mode_show')
c=driver.index('static int publish_mux')
d=driver.index('static int j10_fsa_probe')
e=driver.index('static void j10_fsa_stop')
f=driver.index('static void j10_fsa_remove')
assert 'regmap_write' not in driver[d:e]
assert driver[d:e].index('typec_mux_register') < driver[d:e].index('publish_mux')
assert driver[f:].index('of_remove_property') < driver[f:].index('typec_mux_unregister')
(o/'host-route.h').write_text(tc[cc:tc.index('\n}',cc)+2]+'\n'+
                              driver[a:b]+driver[c:d]+driver[e:f])
print('PASS original relative load order, read-only probe and publication order')
PY
for cc in gcc clang; do
  "$cc" -std=gnu11 -O2 -Wall -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all -I"$o" test.c -o "$o/host-$cc"
  "$o/host-$cc"
done
(cd "$o"; sha256sum -c SHA256SUMS)
