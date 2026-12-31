#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Provide only the dedicated MT6359P SSHUB request to Cezanne's SCP."""
from pathlib import Path
import re
import subprocess as sp
import sys


def patch(dt):
    def get(node, key, kind="x"):
        return sp.check_output(["fdtget", "-t", kind, dt, node, key], text=True).strip()

    def put(node, key, value, kind="x"):
        sp.check_call(["fdtput", "-t", kind, dt, node, key, value])
        if get(node, key, kind) != value:
            raise ValueError(f"Failed to update {node} {key}")

    def props(node):
        return sp.check_output(["fdtget", "-p", dt, node], text=True).split()

    block = "/pwrap@10026000/mt6359-pmic/mt6359regulator"
    scp = "/scp@10700000"
    name = "buck-vcore-sshub"
    rail = block + "/" + name
    supply = "vcore-sshub-supply"
    if (not {"xiaomi,cezanne", "mediatek,mt6885"} <= set(get("/", "compatible", "s").split()) or
            get(block, "compatible", "s") != "mediatek,mt6359p-regulator" or
            get(scp, "compatible", "s") != "mediatek,scp" or
            get(scp, "scp_sramSize") != "180000"):
        raise ValueError("Unexpected J10 SCP or regulator controller")
    children = sp.check_output(["fdtget", "-l", dt, block], text=True).split()
    fields = {"regulator-name": "vcore_sshub", "regulator-min-microvolt": f"{400000:x}",
              "regulator-max-microvolt": f"{1193750:x}"}
    if name in children:
        if set(props(rail)) != {*fields, "phandle"}:
            raise ValueError("Unexpected existing SSHUB request")
        for key, value in fields.items():
            if get(rail, key, "s" if key == "regulator-name" else "x") != value:
                raise ValueError(f"Unexpected existing {key}")
        phandle = get(rail, "phandle")
        if get(scp, supply) != phandle:
            raise ValueError("Wrong SSHUB consumer")
        return
    if supply in props(scp):
        raise ValueError("Existing SSHUB consumer")
    src = sp.check_output(["dtc", "-q", "-I", "dtb", "-O", "dts", dt], text=True)
    if re.search(r'(regulator-compatible = "buck-vcore-sshub"|regulator-name = "vcore_sshub")', src):
        raise ValueError("Duplicate SSHUB controller")
    handles = re.findall(r"^\s*(?:linux,)?phandle = <(0x[0-9a-f]+)>;", src, re.M)
    next_id = max(int(h, 16) for h in handles) + 1
    if next_id >= 0xffffffff:
        raise ValueError("Exhausted phandles")
    phandle = f"{next_id:x}"
    sp.check_call(["fdtput", "-c", dt, rail])
    for key, value in fields.items():
        put(rail, key, value, "s" if key == "regulator-name" else "x")
    put(rail, "phandle", phandle)
    put(scp, supply, phandle)


if __name__ == "__main__":
    patch(Path(sys.argv[1]))
