#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Translate J10 CCCI DT resources without enabling the MD power sequence."""
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys


def patch(dt):
    def get(node, key, typ="x"):
        return sp.check_output(["fdtget", "-t", typ, dt, node, key], text=True).strip()

    def put(node, key, *values, typ="x"):
        values = [format(v, "x") if isinstance(v, int) else v for v in values]
        sp.check_call(["fdtput", "-t", typ, dt, node, key, *values])
        if get(node, key, typ) != " ".join(values):
            raise ValueError(f"DT property mismatch in {node} {key}")

    def phandle(node):
        if "phandle" not in sp.check_output(["fdtget", "-p", dt, node], text=True).split():
            src = sp.check_output(["dtc", "-q", "-I", "dtb", "-O", "dts", dt], text=True)
            handles = re.findall(r"^\s*phandle = <(0x[0-9a-f]+)>;", src, re.M)
            put(node, "phandle", max(int(h, 16) for h in handles) + 1)
        return get(node, "phandle")

    md, dp, cc = "/mddriver", "/dpmaif@10014000", "/ap_ccif0@10209000"
    infra, spm = "/infracfg_ao@10001000", "/sleep@10006000"
    if ("xiaomi,cezanne" not in get("/", "compatible", "s").split() or
            get(md, "reg") != "0 10209000 0 1000 0 1020a000 0 1000" or
            get(md, "interrupts") != "0 4e 1 0 c2 4 0 c3 4" or
            get(md, "mediatek,mdhif_type") != "6" or
            get(dp, "interrupts") != "0 d1 4" or
            get(dp, "reg") != "0 10014000 0 1000 0 1022d000 0 1000 0 1022c000 0 1000 0 1022e000 0 1000"):
        raise ValueError("Unexpected Cezanne CCCI hardware resources")

    # The legacy binding provides all 11 clocks on mddriver.
    names = get(md, "clock-names", "s").split()
    clocks = get(md, "clocks").split()
    if (len(names) != 11 or len(clocks) != 22 or
            clocks[2::2] != [phandle(infra)] * 10 or
            clocks[3::2] != "69 38 2c 2f 27 28 5f 60 6b 5e".split()):
        raise ValueError("J10 clock table changed")
    # Keep the legacy mddriver clocks intact. A dedicated provider avoids
    # competing with the partial GCE and PMIC providers on infracfg_ao.
    provider = "/j10-md1-power"
    if provider[1:] not in sp.check_output(["fdtget", "-l", dt, "/"], text=True).split():
        sp.check_call(["fdtput", "-c", dt, provider])
    put(provider, "compatible", "xiaomi,cezanne-md1-power", typ="s")
    put(provider, "#power-domain-cells", 0)
    put(provider, "#clock-cells", 1)
    domain = phandle(provider)
    put(md, "power-domains", domain)
    clocks[2::2] = [domain] * 10
    for node, start, end in [(dp, 1, 3), (cc, 3, 11)]:
        put(node, "clock-names", *names[start:end], typ="s")
        put(node, "clocks", *clocks[start*2:end*2])

    put(spm, "compatible", "mediatek,sleep", "syscon", typ="s")
    put(md, "ccci-infracfg", phandle(infra))
    put(md, "ccci-topckgen", phandle("/topckgen@10000000"))
    put(md, "ccci-spmsleep", phandle(spm))
    for key, value in {
            "ap-plat-info": 6885, "md-generation": 6297,
            "mdhif-type": get(md, "mediatek,mdhif_type"),
            "cldma-capability": get(md, "mediatek,cldma_capability"),
            "offset-epon-md1": 0x2844, "boot-status-value": 0x5443000c,
            "power-flow-config": 0x23, "srclken-o1": 1 << 21}.items():
        put(md, "mediatek," + key, value)

    # MT6359P uses VPU as VRFDIG. MT6315 S3 supplies the other three rails.
    s3 = "/spmi@10027000/mt6315@3/mt6315_3_regulator/"
    pmic = "/pwrap@10026000/mt6359-pmic/mt6359regulator/"
    put(pmic + "buck_vpu", "regulator-compatible", "buck-vpu", typ="s")
    for key, node in [("vmodem", s3 + "3_vbuck1"), ("vnr", s3 + "3_vbuck3"),
                      ("vsram", s3 + "3_vbuck4"), ("vdigrf", pmic + "buck_vpu")]:
        put(md, "md-" + key + "-supply", phandle(node))
    put(dp, "mediatek,plat-info", 6885)
    put(dp, "mediatek,dpmaif-ver", 2)
    put(dp, "mediatek,dpmaif-cap", get(dp, "mediatek,dpmaif_capability"))
    put(dp, "dpmaif-infracfg", phandle(infra))
    put(cc, "compatible", "mediatek,ccci_ccif", "mediatek,ap_ccif0", typ="s")
    put(cc, "reg", *get(md, "reg").split())
    put(cc, "interrupts", *get(md, "interrupts").split()[3:])
    put(cc, "mediatek,sram-size", 512)
    put(cc, "ccif-pericfg", phandle("/pericfg@10003000"))
    # No xiaomi,cezanne-ack-modem until MD1 power and PMIC are ready.


if __name__ == "__main__":
    src, dst = map(Path, sys.argv[1:])
    if src.resolve() == dst.resolve():
        raise ValueError("Use a separate DTB for the offline test")
    shutil.copyfile(src, dst)
    patch(dst)
