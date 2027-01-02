#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check an already merged J10 DTB. Never edit the supplied tree."""
import argparse
import subprocess as sp


def check(path, btif_only=False, *, bt_only=False):
    def get(node, key, typ="x"):
        return sp.check_output(["fdtget", "-t", typ, path, node, key], text=True).split()

    def expect(node, key, *expected, typ="x"):
        actual = get(node, key, typ)
        want = [format(v, "x") if isinstance(v, int) else v for v in expected]
        if actual != want:
            raise ValueError(f"{node} {key}: expected {want}, got {actual}")

    def require_enabled(node):
        props = sp.check_output(["fdtget", "-p", path, node], text=True).split()
        if "status" in props and get(node, "status", "s") not in (["okay"], ["ok"]):
            raise ValueError(f"{node} is disabled")
        return props

    if "xiaomi,cezanne" not in get("/", "compatible", "s"):
        raise ValueError("Requires the Cezanne board DT")
    host = "/btif@1100c000"
    bt = "/bt@18000000"
    con = "/consys@18000000"
    shared = "/reserved-memory/consys-reserve-memory"
    provider = "/infracfg_ao@10001000"
    require_enabled(provider)
    if "mediatek,infracfg_ao" not in get(provider, "compatible", "s"):
        raise ValueError("Incorrect MT6885 infrastructure clock provider")
    expect(provider, "reg", 0, 0x10001000, 0, 0x1000)
    expect(provider, "#clock-cells", 1)
    infra, = get(provider, "phandle")
    if int(infra, 16) in (0, 0xffffffff):
        raise ValueError("Invalid infrastructure clock phandle")
    require_enabled(host)
    expect(host, "compatible", "mediatek,btif", typ="s")
    expect(host, "reg", 0, 0x1100c000, 0, 0x1000, 0, 0x11000d80, 0, 0x80,
           0, 0x11000e00, 0, 0x80)
    expect(host, "interrupts", 0, 158, 4, 0, 152, 4, 0, 153, 4)
    expect(host, "clocks", infra, 29, infra, 112)
    expect(host, "clock-names", "btifc", "apdmac", typ="s")
    if btif_only:
        print("J10 BTIF registers, IRQs and clocks PASS")
        return
    expect(bt, "compatible", "mediatek,bt", typ="s")
    addresses = (0x18000000, 0x18001000, 0x18050000, 0x18060000,
                 0x18800000, 0x18812000, 0x10001000)
    expect(bt, "reg", *(v for a in addresses for v in (0, a, 0, 0x1000)))
    expect(bt, "interrupts", 0, 376, 4, 0, 377, 4)
    if "flavor-bin" in require_enabled(bt):
        raise ValueError("Unexpected alternate firmware flavor")
    props = require_enabled(con)
    if "mediatek,mt6885-consys" not in get(con, "compatible", "s"):
        raise ValueError("Missing the MT6885 CONSYS device used by bt_reg_init")
    # The 096 input tree has no radio list. Check the final tree after applying
    # its overlay, when ConnV2 must see exactly one Bluetooth worker.
    if bt_only:
        if "radio-support" not in props:
            raise ValueError("Missing CONSYS radio-support in the Bluetooth image")
        # Check the terminating NUL too. Whitespace splitting can hide an
        # extra empty entry or a name that the driver would not match.
        expect(con, "radio-support", *b"bt\0", typ="bx")
    expect(con, "memory-region", *get(shared, "phandle"))
    expect(shared, "size", 0, 0x450000)
    expect(shared, "no-map")
    pmic = "/pwrap@10026000/mt6359-pmic"
    expect(con, "pmic", *get(pmic, "phandle"))
    for name in ("vcn13", "vcn18", "vcn33_1_bt"):
        expect(con, name + "-supply", *get(pmic + "/mt6359regulator/ldo_" + name, "phandle"))
    print("J10 BTIF, Bluetooth, PMIC, CONSYS and EMI bindings PASS" +
          (" (BT-only radio list)" if bt_only else ""))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--btif-only", action="store_true", help="Check only BTIF and its clocks")
    mode.add_argument("--bt-only", action="store_true", help="Require the final Bluetooth-only radio list")
    parser.add_argument("dtb")
    args = parser.parse_args()
    check(args.dtb, args.btif_only, bt_only=args.bt_only)
