# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the J10 control paths without any phone or fingerprint input."""
from pathlib import Path
import re
import subprocess as sp
import sys

here = Path(__file__).resolve().parent
base = here.parents[2]
work = base / "out" / "fp068"
sys.path.insert(0, str(here.parent / "spi"))
import dt

dt.verify(base / "out/v4-068p/merged.dtb")
print("068p Goodix wiring PASS", flush=True)
stock = base / "stock/drivers/input/fingerprint/goodix"
src = (here / "j10-goodix.c").read_text()
selector = (here / "tee-select.h").read_text()
tee = (work / "isee/tz_driver/teei_fp.c").read_text()
stock_id = (stock / "gf_spi_tee.c").read_text().split("struct TEEC_UUID uuid_ta_gf = ")[1].split(";")[0]
stock_init = tee.split("static struct TEEC_UUID uuid_fp = ")[1].split(";")[0]
abi = (stock / "gf_spi_tee.h").read_text()
macros = dict(re.findall(r"^#define\s+(GF_IOC_\w+)\s+(.+)$", abi, re.M))
local = (here / "goodix-abi.h").read_text()
compat = []
for name in re.findall(r"^#define\s+(GF_IOC_\w+)", local, re.M):
    compat.append(f"static_assert({name} == ({macros[name]}));")
assert len(compat) == 12
assert not re.search(r"case GF_IOC_(TRANSFER|INPUT|NAV|REMOVE)", src)
probe = src[src.index("static int gf_probe("):src.index("static void gf_remove(")]
assert probe.index("gf_identify(") < probe.index("j10_teei_goodix_detected()") < probe.index("cdev_device_add(")
assert probe.index("gf_identify(") < probe.index("goto off;", probe.index("gf_identify(")) < probe.index("j10_teei_goodix_detected()")
assert "kfree(rx);" in src and "kfree(tx);" in src

parts = [
    ("static int gf_xfer(", "static int gf_open("),
]
impl = "\n".join(src[src.index(start):src.index(stop)] for start, stop in parts)
route = selector[selector.index("static DEFINE_MUTEX("):]
mock = (here / "test.c").read_text()
unit = (mock.replace("/* ABI */", "\n".join(compat))
        .replace("/* MODULE */", impl).replace("/* SELECT */", route)
        .replace("/* STOCK UUID */", stock_id).replace("/* DEFAULT UUID */", stock_init))
test = work / "gf-test.c"
test.write_text(unit)
sp.run(["cc", "-std=gnu11", "-Wall", "-Werror", "-fsanitize=undefined",
        "-fno-sanitize-recover=all", "-I", here, test, "-o", work / "gf-test"], check=True)
sp.run([work / "gf-test"], check=True)


def symbols(ko, option="--show-exports"):
    lines = sp.check_output(["modprobe", option, ko], text=True).splitlines()
    return {name: crc for crc, name in (s.split() for s in lines)}


previous = base / "out/peripherals068/ko"
before = symbols(previous / "isee.ko")
after = symbols(work / "ko/isee.ko")
added = "j10_teei_goodix_detected"
assert after.keys() - before.keys() == {added}
assert all(after[k] == v for k, v in before.items())
imports = symbols(work / "ko/j10-goodix.ko", "--dump-modversions")
assert imports[added] == after[added]
display = symbols(previous / "mtk_disp_notify.ko")
for name in ("mtk_disp_notifier_register", "mtk_disp_notifier_unregister"):
    assert imports[name] == display[name]
print(f"All {len(before)} isee export CRCs preserved. Goodix and display dependencies PASS")
