#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Extract the v02 64-bit slot map from the pinned J10 sources."""
from pathlib import Path
import re

table = Path("scp_ipi_table.h").read_text()
words = {name: int(size) for name, size in re.findall(
    r"^#define\s+(PIN_\w+)\s+(\d+)", Path("scp_mbox_layout.h").read_text(), re.M
)}
legacy = Path("scp_ipi_wrapper.h").read_text().split("enum ipi_id {")[1].split("};")[0]
ids = [name.strip() for name in legacy.split(",") if name.strip()]
if ids != ["IPI_MPOOL", "IPI_CHRE", "IPI_CHREX", "IPI_SENSOR", "SCP_NR_IPI"]:
    raise ValueError("unexpected legacy IPI IDs")
print("/* Generated from the pinned MT6885 mailbox and IPI tables. */")
for number, name in enumerate(ids[1:-1], start=1):
    print(f"#define J10_{name} {number}")

# scp/v02/scp_wrapper_ipi.c:mbox_setup_pin_table assigns TX before RX.
slots = [0] * 5
pins = {}
for direction in ("send", "recv"):
    array = table.split(f"scp_mbox_pin_{direction}[] = {{")[1].split("};")[0]
    for mbox, size, name in re.findall(
        r"\{(\d+),\s+(?:\d+,\s+)+(PIN_\w+),\s+0,\s+(IPI_\w+),", array
    ):
        box = int(mbox)
        pins[direction, name] = (box, slots[box], words[size])
        slots[box] += (words[size] + 1) // 2
        if slots[box] > 32:
            raise ValueError(f"pin {name} exceeds mailbox {box}")
for core in (0, 1):
    for tag, direction, name, expected in (
        ("READY", "recv", "IN_SCP_READY", (1 + core * 2, [20, 15][core], 1)),
        ("TX", "send", "OUT_SCP_MPOOL", (2 + core * 2, 0, 34)),
        ("RX", "recv", "IN_SCP_MPOOL", (2 + core * 2, 17, 30)),
    ):
        layout = pins[direction, f"IPI_{name}_{core}"]
        if layout != expected:
            raise ValueError(f"unexpected {name}_{core} {layout}")
        box, bit, count = layout
        print(f"#define J10_{tag}{core} {{ {box}, {bit}, {count} }}")

# C_SLEEP travels on mailbox 1 separately from the legacy signal pool.
for direction, tag, expected in (("send", "TX", (1, 2, 2)), ("recv", "ACK", (1, 26, 1))):
    sleep = pins[direction, "IPI_OUT_C_SLEEP_0"]
    if sleep != expected:
        raise ValueError(f"unexpected C_SLEEP_0 {direction} {sleep}")
    print(f"#define J10_SLEEP_{tag}_BIT {sleep[1]}")

# The optional v02 logger announces itself during startup on mbox3.
logger = pins["recv", "IPI_IN_LOGGER_CTRL"]
if logger != (3, 12, 6):
    raise ValueError(f"unexpected logger RX {logger}")
print(f"#define J10_LOGGER_BIT {logger[1]}")
for token in ("INIT", "WAKEUP"):
    name = "SCP_LOGGER_IPI_" + token
    value = re.search(rf"^#define\s+{name}\s+(0x[0-9A-Fa-f]+)", Path("scp_logger.c").read_text(), re.M)
    if not value:
        raise ValueError(f"missing {name}")
    print(f"#define J10_LOGGER_{token} {value[1]}")
