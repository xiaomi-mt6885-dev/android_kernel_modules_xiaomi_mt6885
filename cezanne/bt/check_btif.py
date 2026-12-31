#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check saved logs for J10 BTIF registration. Exit 0 registered, 1 failed, 2 incomplete.

Use one full boot log and a same-boot snapshot containing /proc/modules lines
plus the two resolved sysfs links shown in BTIF.md. No device operations.
"""
import argparse
import re
from pathlib import Path

RELEASE = "6.18.39-android17-6-g17b650a4e41b-ab17093686-4k"
LINKS = ("/sys/bus/platform/devices/1100c000.btif/driver -> /sys/bus/platform/drivers/mtk_btif",
         "/sys/bus/platform/drivers/mtk_btif/module -> /sys/module/btif_drv")
BANK = re.compile(r"MTK-BTIF(?:-DMA)?\[I\][^:\n]+:(get btif|tx_dma|rx_dma) "
                  r"irq\((-?\d+)\),register base\(0x([0-9a-fA-F]+)\)")
FIFO = ("vFIFO", r"_btif_vfifo_init:alloc vFIFO succeed in arch64")
PROBE = (
    ("gate 29", r"j10-btif: gate 29 registered, enabled=[01]\b"),
    ("BTIF clock", r"\[CCF\]clk_btif="),
    ("APDMA clock", r"\[CCF\]clk_btif_apdma="),
    ("BTIF mapping", r"get btif irq\("),
    ("BTIF address", r"get register phy base\(0x1100c000\)"),
    ("TX mapping", r"tx_dma irq\("),
    ("TX address", r"get phy base dma_dir\(1\)\(0x11000d80\)"),
    FIFO,
    ("RX mapping", r"rx_dma irq\("),
    ("RX address", r"get phy base dma_dir\(0\)\(0x11000e00\)"),
    FIFO,
    ("RX worker", r"_btif_rx_btm_init:btif_rxd start to work!"),
    ("TX context", r"_btif_tx_ctx_init:succeed"),
)
EXPECTED = [name for name, _ in PROBE]
FAILURE = re.compile(
    r"failed to prepare BTIF clocks|"
    r"(?:j10[-_]btif[-_]clock|btif_drv).*(?:Unknown symbol|Invalid module format|"
    r"disagrees about version|section size must match|rc=-?[1-9])|"
    r"MTK-BTIF.*(?:cannot get clk_|can't get clk_|clk_prepare failed|kmalloc memory fail|"
    r"registered failed|_btif_tx_fifo_init failed|allocation failed|init failed|CG failed|"
    r"get phy base fail|get register phy base from DTS fail)"
)


def inspect(log, snapshot, release=RELEASE):
    missing, errors = [], []
    versions = re.findall(r"\bLinux version (\S+)", log)
    if not versions:
        missing.append("kernel banner")
    elif versions != [release]:
        errors.append("unexpected kernel release or multiple boots")
    if "Machine model: MT6889Z/CZA" not in log:
        missing.append("CZA board banner")
    if not re.search(r"cezanne: module i2c-clock rc=0\b", log):
        missing.append("i2c-clock (APDMA 112)")
    errors.extend(m[0] for m in FAILURE.finditer(log))

    trace = "\n".join(line for line in log.splitlines()
                      if "MTK-BTIF" in line or "j10-btif:" in line)
    events = []
    for label, pattern in dict(PROBE).items():
        hits = list(re.finditer(pattern, trace))
        count = EXPECTED.count(label)
        if len(hits) < count:
            missing.append(label)
        elif len(hits) > count:
            errors.append("repeated " + label)
        events.extend((hit.start(), label) for hit in hits)
    if len(events) == len(EXPECTED) and [x for _, x in sorted(events)] != EXPECTED:
        errors.append("unexpected BTIF probe order")

    banks = list(BANK.finditer(trace))
    if len(banks) != 3:
        missing.append("three IRQ and MMIO pairs")
    for field, base, name in ((2, 10, "IRQ"), (3, 16, "register mapping")):
        values = [int(bank[field], base) for bank in banks]
        if any(value <= 0 for value in values) or len(set(values)) != len(values):
            errors.append("invalid or duplicate " + name)

    for mod in ("i2c_clock", "j10_btif_clock", "btif_drv"):
        if not re.search(r"^" + mod + r"\s+\d+\s+\d+\s+\S+\s+Live\b", snapshot, re.M):
            missing.append(mod + " Live")
    for link in LINKS:
        if link not in snapshot.splitlines():
            missing.append(link.split(" -> ")[0])
    return (1 if errors else 2 if missing else 0), errors, missing


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dmesg", type=Path)
    parser.add_argument("--snapshot", type=Path, required=True)
    parser.add_argument("--release", default=RELEASE, help="expected uname -r")
    args = parser.parse_args()
    log = args.dmesg.read_text(errors="replace")
    code, errors, missing = inspect(log, args.snapshot.read_text(), args.release)
    if "module bt_drv_6885: .gnu.linkonce.this_module section size" in log:
        print("Separate vendor bt_drv_6885 ABI rejection seen.")
    print(("REGISTERED", "FAIL", "INCOMPLETE")[code] + " (BTIF registration only)")
    for error in errors:
        print("Error:", error)
    if missing:
        print("Missing:", ", ".join(missing))
    return code


if __name__ == "__main__":
    raise SystemExit(main())
