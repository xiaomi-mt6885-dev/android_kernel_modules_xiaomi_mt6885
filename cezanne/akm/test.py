# SPDX-License-Identifier: GPL-2.0-only
"""Check J10 wiring and run the module's actual control and sampling paths on a fake bus."""
from pathlib import Path
import subprocess as sp
import sys

here = Path(__file__).resolve().parent
base = here.parents[2]
work = base / "out" / "akm068"
work.mkdir(exist_ok=True)


def check_tree(tree):
    def prop(path, key, kind="x"):
        text = sp.check_output(["fdtget", "-t", kind, tree, path, key], text=True).strip()
        return text if kind == "s" else [int(v, 16) for v in text.split()]

    bus = "/i2c9@11CB1000"
    node = bus + "/akm09970@d"
    state = "/pinctrl/reset_akm09970@gpio27"
    assert prop(bus, "id") == [9]
    if tree != base / "backups/live.dtb":
        assert prop("/aliases", "i2c9", "s") == bus
    assert prop(bus, "reg")[:4] == [0, 0x11cb1000, 0, 0x1000]
    assert prop(bus, "status", "s") in ("ok", "okay")
    assert prop(node, "status", "s") in ("ok", "okay")
    assert prop(node, "compatible", "s") == "akm,akm09970"
    assert prop(node, "reg") == [13]
    assert prop(node, "akm,measure-freq-hz") == [100]
    assert prop("/pinctrl", "compatible", "s") == "mediatek,mt6885-pinctrl"
    pin = prop("/pinctrl", "phandle")
    assert prop(node, "akm,gpio-reset") == pin + [27, 0]
    assert prop(node, "akm,gpio-irq") == pin + [0, 0x2002]
    assert prop(node, "pinctrl-names", "s") == "default"
    assert prop(node, "pinctrl-0") == prop(state, "phandle")
    assert prop(state + "/pins_cmd_dat", "pinmux") == [27 << 8]
    assert prop(state + "/pins_cmd_dat", "output-high") == []
    print("AKM wiring PASS", tree, flush=True)


check_tree(base / "backups/live.dtb")
for path in sys.argv[1:] or [base / "out/merged.dtb"]:
    check_tree(path)

code = (here / "j10-akm09970.c").read_text()
blocks = [
    ("static_assert(", "static const struct class akm_class"),
    ("static int akm_identify(", "static const struct file_operations"),
    ("static void akm_detach(", "static int akm_probe("),
    ("static int akm_suspend(", "static DEFINE_SIMPLE_DEV_PM_OPS("),
]
impl = "\n".join(code[code.index(start):code.index(stop)] for start, stop in blocks)
mock = (here / "test.c").read_text()
test = work / "akm-test.c"
test.write_text(mock.replace("/* MODULE */", impl))
sp.run(["cc", "-Wall", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
        "-iquote", base / "stock/include/uapi/linux", test, "-o", work / "akm-test"], check=True)
sp.run([work / "akm-test"], check=True)
