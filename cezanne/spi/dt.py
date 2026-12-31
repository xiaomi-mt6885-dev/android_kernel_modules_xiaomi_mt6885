# SPDX-License-Identifier: GPL-2.0-only
"""Scope the ACK SPI host to the J10 fingerprint controller and verify the overlay."""
from pathlib import Path
import shutil
import subprocess as sp
import sys

SPI = "/spi1@11010000"
SOCKET = SPI + "/fingerprint@0"
LDO = "/mt6360_ldo_dts"
PMU = "/i2c5@11F00000/subpmic@34"
COMPAT = "xiaomi,cezanne-spi1 mediatek,mt6765-spi"


def get(dt, node, name, kind="x"):
    return sp.check_output(["fdtget", "-t", kind, dt, node, name], text=True).strip()


def check(dt, node, prop, expected, kind="x"):
    actual = get(dt, node, prop, kind)
    if actual != expected:
        raise ValueError(f"Unexpected {node} {prop} = {actual}, expected {expected}")


def common(dt):
    if "xiaomi,cezanne" not in get(dt, "/", "compatible", "s").split():
        raise ValueError("Expected Cezanne")
    check(dt, SPI, "reg", "0 11010000 0 100")
    check(dt, SPI, "interrupts", "0 a0 4")
    check(dt, SPI, "mediatek,pad-select", "0")
    check(dt, SPI, "clock-names", "parent-clk sel-clk spi-clk", "s")
    top = get(dt, "/topckgen@10000000", "phandle")
    infra = get(dt, "/infracfg_ao@10001000", "phandle")
    check(dt, SPI, "clocks", f"{top} 53 {top} 1c {infra} 3b")
    check(dt, PMU, "mediatek,ldo-regulators", get(dt, LDO, "phandle"))
    check(dt, LDO + "/ldo1", "regulator-compatible", "LDO1", "s")
    check(dt, LDO + "/ldo1", "regulator-name", "VFP", "s")


def patch(dt):
    common(dt)
    if get(dt, SPI, "compatible", "s") not in ("mediatek,mt6765-spi", COMPAT):
        raise ValueError("Unexpected SPI host binding")
    aliases = sp.check_output(["fdtget", "-p", dt, "/aliases"], text=True).split()
    if "spi1" in aliases:
        check(dt, "/aliases", "spi1", SPI, "s")
    sp.check_call(["fdtput", "-t", "s", dt, SPI, "compatible", *COMPAT.split()])
    sp.check_call(["fdtput", "-t", "s", dt, "/aliases", "spi1", SPI])


def verify(dt):
    common(dt)
    check(dt, SPI, "compatible", COMPAT, "s")
    check(dt, "/aliases", "spi1", SPI, "s")
    check(dt, SOCKET, "compatible", "goodix,goodix-fp", "s")
    check(dt, SOCKET, "status", "okay", "s")
    check(dt, SOCKET, "reg", "0")
    check(dt, SOCKET, "spi-max-frequency", "7a1200")
    check(dt, SOCKET, "vfp-supply", get(dt, LDO + "/ldo1", "phandle"))
    check(dt, LDO + "/ldo1", "regulator-min-microvolt", "124f80")
    check(dt, LDO + "/ldo1", "regulator-max-microvolt", "36ee80")
    check(dt, LDO + "/ldo2", "regulator-name", "vtp", "s")
    check(dt, "/fingerprint", "interrupt-parent", get(dt, "/pinctrl", "phandle"))
    check(dt, "/fingerprint", "interrupts", "f 1 f 0")
    states = ["default", "reset_high", "reset_low", "eint_init"]
    check(dt, "/fingerprint", "pinctrl-names", " ".join(states), "s")
    for i, name in enumerate(states):
        node = "/pinctrl/state_" + name
        check(dt, "/fingerprint", f"pinctrl-{i}", get(dt, node, "phandle"))
        if i:
            check(dt, node + "/pins_cmd_dat", "pinmux", "f00" if i == 3 else "e00")


if __name__ == "__main__":
    src, overlay, out = map(Path, sys.argv[1:])
    base, merged = out / "spi1-base.dtb", out / "spi1-merged.dtb"
    if src.resolve() in (base.resolve(), merged.resolve()):
        raise ValueError("Use an independent source DT")
    shutil.copyfile(src, base)
    patch(base)
    sp.check_call(["fdtoverlay", "-i", base, "-o", merged, overlay])
    verify(merged)
    print("J10 SPI1, CS0, VFP, touch, IRQ and pinctrl PASS")
