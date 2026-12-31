#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Attach the stock MT6885 CONSYS reservation and MT6359P consumer supplies."""
from pathlib import Path
import re
import subprocess as sp
import sys


def patch(dt):
    def get(node, key, typ="x"):
        return sp.check_output(["fdtget", "-t", typ, dt, node, key], text=True).strip()

    def put(node, key, value, typ="x"):
        sp.check_call(["fdtput", "-t", typ, dt, node, key, value])
        if get(node, key, typ) != value:
            raise ValueError(f"{node} {key} did not read back")

    con = "/consys@18000000"
    rmem = "/reserved-memory/consys-reserve-memory"
    pmic = "/pwrap@10026000/mt6359-pmic"
    if "xiaomi,cezanne" not in get("/", "compatible", "s").split():
        raise ValueError("Cezanne DTB required")
    if (get(con, "compatible", "s") != "mediatek,mt6885-consys" or
            get(rmem, "size") != "0 450000" or get(rmem, "no-map") or
            get(rmem, "alignment") != "0 100000"):
        raise ValueError("Unexpected CONSYS binding or carveout")
    props = sp.check_output(["fdtget", "-p", dt, rmem], text=True).split()
    if "phandle" not in props:
        src = sp.check_output(["dtc", "-q", "-I", "dtb", "-O", "dts", dt], text=True)
        handles = re.findall(r"^\s*phandle = <(0x[0-9a-f]+)>;", src, re.M)
        put(rmem, "phandle", format(max(int(h, 16) for h in handles) + 1, "x"))
    put(con, "memory-region", get(rmem, "phandle"))
    put(con, "pmic", get(pmic, "phandle"))
    for supply in ("vcn13", "vcn18", "vcn33_1_bt", "vcn33_1_wifi", "vcn33_2_wifi"):
        node = pmic + "/mt6359regulator/ldo_" + supply
        if get(node, "regulator-name", "s") != supply:
            raise ValueError(f"Unexpected supply {node}")
        put(node, "regulator-compatible", "ldo-" + supply.replace("_", "-"), "s")
        put(con, supply + "-supply", get(node, "phandle"))


if __name__ == "__main__":
    patch(Path(sys.argv[1]))
