# SPDX-License-Identifier: GPL-2.0-only
"""Connect the modular MT6885 GPS data link to the existing J10 carveout."""
import re
import subprocess as sp

GPS = "/gps@18C00000"
POOL = "/reserved-memory/gps-reserve-memory"


def get(dt, node, key, kind="x"):
    return sp.check_output(["fdtget", "-t", kind, dt, node, key], text=True).strip()


def expect(dt, node, key, value, kind="x"):
    if get(dt, node, key, kind) != value:
        raise ValueError(f"Unexpected {node} {key}")


def props(dt, node):
    return set(sp.check_output(["fdtget", "-p", dt, node], text=True).split())


def handles(dt):
    src = sp.check_output(["dtc", "-q", "-I", "dtb", "-O", "dts", dt], text=True)
    return [int(h, 16) for h in re.findall(
        r"^\s*(?:linux,)?phandle = <(0x[0-9a-f]+)>;", src, re.M)]


def pool_handle(dt):
    ref = get(dt, POOL, "phandle")
    value = int(ref, 16)
    if not 0 < value < 0xffffffff or handles(dt).count(value) != 1:
        raise ValueError("Invalid GPS pool phandle")
    return ref


def resources(dt):
    if get(dt, "/", "compatible", "s").split()[:2] != ["xiaomi,cezanne", "mediatek,mt6885"]:
        raise ValueError("Cezanne MT6885 required")
    for node in ("/", "/reserved-memory"):
        expect(dt, node, "#address-cells", "2")
        expect(dt, node, "#size-cells", "2")
    expect(dt, "/reserved-memory", "ranges", "")
    expect(dt, GPS, "compatible", "mediatek,mt6885-gps", "s")
    gps_props = props(dt, GPS)
    if "b13b14-status-addr" in gps_props:
        raise ValueError("J10 has no MD to GPS status register")
    if gps_props & {"emi-addr", "emi-size"}:
        raise ValueError("GPS already has an LK memory configuration")
    if props(dt, POOL) & {"reg", "reusable", "linux,phandle", "linux,cma-default", "linux,dma-default"}:
        raise ValueError("Expected a standalone dynamic GPS reservation")
    for node in (GPS, POOL):
        if "status" in props(dt, node):
            expect(dt, node, "status", "okay", "s")
    expect(dt, POOL, "compatible", "mediatek,gps-reserve-memory", "s")
    expect(dt, POOL, "no-map", "")
    expect(dt, POOL, "size", "0 100000")
    expect(dt, POOL, "alignment", "0 100000")
    expect(dt, POOL, "alloc-ranges", "0 40000000 0 80000000")


def prepare_base(dt):
    resources(dt)
    if "phandle" in props(dt, POOL):
        ref = pool_handle(dt)
    else:
        highest = max(handles(dt), default=0)
        if "memory-region" in props(dt, GPS) or highest >= 0xfffffffe:
            raise ValueError("Cannot allocate a unique GPS pool phandle")
        ref = f"{highest + 1:x}"
        sp.check_call(["fdtput", "-t", "x", dt, POOL, "phandle", ref])
    if "memory-region" not in props(dt, GPS):
        sp.check_call(["fdtput", "-t", "x", dt, GPS, "memory-region", ref])
    expect(dt, GPS, "memory-region", ref)


def check(dt):
    resources(dt)
    expect(dt, GPS, "memory-region", pool_handle(dt))
    expect(dt, GPS, "status", "okay", "s")
    expect(dt, GPS, "reg-names", "conn_infra_base conn_gps_base status_dummy_cr tia_gps", "s")
    expect(dt, GPS, "reg", "0 18000000 0 100000 0 18c00000 0 100000 0 10003304 0 4 0 1001c018 0 c")
    expect(dt, GPS, "interrupts", " ".join(f"0 {irq:x} 4" for irq in range(383, 390)))
    names = ["default"]
    nodes = ["gps_default"]
    for band in ("l1", "l5"):
        names.extend(f"gps_{band}_lna_{mode}" for mode in ("disable", "dsp_ctrl", "enable"))
        nodes.extend(f"gps_{band}_lna@{n}" for n in range(3))
    expect(dt, GPS, "pinctrl-names", " ".join(names), "s")
    for i, pin in enumerate(nodes):
        expect(dt, GPS, f"pinctrl-{i}", get(dt, "/pinctrl/" + pin, "phandle"))
