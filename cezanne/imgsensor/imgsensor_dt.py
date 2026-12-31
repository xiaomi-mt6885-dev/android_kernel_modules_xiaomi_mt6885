#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""J10 MAIN camera bindings and strict checks for the merged board tree."""
import argparse
from pathlib import Path
from shutil import copyfile
from subprocess import check_call, check_output

CAM = "/kd_camera_hw1@1a004000"
IO = "/pwrap@10026000/mt6359-pmic/mt6359regulator/ldo_vcamio"
FAN = "/i2c7@11D03000/onsemi,ldo@35"
BUS = "/i2c2@11D01000"
TOP = "/topckgen@10000000"
SEN = "/seninf_top@1a004000"


def get(dt, node, key, kind="s"):
    return check_output(["fdtget", "-t", kind, dt, node, key], text=True).strip()


def match(dt, node, key, expected, kind="s"):
    actual = get(dt, node, key, kind)
    if actual != expected:
        raise ValueError(f"{node} {key}: expected {expected!r}, got {actual!r}")


def handle(dt, node):
    value = get(dt, node, "phandle", "x")
    if not 0 < int(value, 16) < 0xffffffff:
        raise ValueError(f"invalid phandle for {node}")
    return value


def bindings(dt):
    if get(dt, "/", "compatible").split()[:2] != ["xiaomi,cezanne", "mediatek,mt6885"]:
        raise ValueError("Cezanne MT6885 DT required")
    match(dt, CAM, "compatible", "mediatek,imgsensor")
    match(dt, "/pinctrl", "compatible", "mediatek,mt6885-pinctrl")
    match(dt, IO, "regulator-name", "vcamio")
    match(dt, IO, "regulator-min-microvolt", "1700000", "u")
    match(dt, IO, "regulator-max-microvolt", "1900000", "u")
    gpio = handle(dt, "/pinctrl")
    # Explicit GPIO claims keep reset and the DVDD switch owned at the same
    # time. The separate legacy pinctrl states would release the previous pin.
    return [(IO, "regulator-compatible", "ldo-vcamio", "s"),
            (CAM, "cam0-reset-gpios", f"{gpio} 91 0", "x"),
            (CAM, "cam0-pdn-gpios", f"{gpio} 85 0", "x")]


def prepare_base(dt):
    additions = []
    for node, prop, value, kind in bindings(dt):
        props = check_output(["fdtget", "-p", dt, node], text=True).split()
        if prop in props:
            match(dt, node, prop, value, kind)
        else:
            additions.append((node, prop, value, kind))
    for node, prop, value, kind in additions:
        check_call(["fdtput", "-t", kind, dt, node, prop, *value.split()])
        match(dt, node, prop, value, kind)


def check(dt):
    for item in bindings(dt):
        match(dt, *item)
    match(dt, CAM, "cam0_enable_sensor", "imx682sunny_mipi_raw")
    match(dt, "/aliases", "i2c2", BUS)
    match(dt, BUS, "compatible", "mediatek,mt6873-i2c")
    for key, value in [("clock-frequency", 400000), ("id", 2), ("scl-gpio-id", 141),
                       ("sda-gpio-id", 142), ("ch-offset-i2c", 0x100)]:
        match(dt, BUS, key, str(value), "u")
    main = BUS + "/camera_main@34"
    for node in (BUS, CAM, main, IO, FAN):
        match(dt, node, "status", "okay")
    match(dt, main, "reg", "34", "x")
    match(dt, main, "compatible", "mediatek,camera_main")
    match(dt, FAN, "compatible", "onsemi,fan53870")
    for suffix, node, name in [("a", FAN + "/on,fan53870@4", "fan53870-l5"),
                               ("io", IO, "vcamio"),
                               ("d", FAN + "/on,fan53870@2", "fan53870-l3")]:
        match(dt, CAM, f"cam0_vcam{suffix}-supply", handle(dt, node), "x")
        match(dt, node, "regulator-name", name)
    names = get(dt, CAM, "pinctrl-names").split()
    states = [("cam0_rst0", "cam0@0", "9100", "output-low"),
              ("cam0_rst1", "cam0@1", "9100", "output-high"),
              ("cam0_pnd0", "cam0@2", "8500", "output-low"),
              ("cam0_pnd1", "cam0@3", "8500", "output-high"),
              ("cam0_mclk_off", "camera_pins_cam0_mclk_off", "9500", "drive-strength"),
              ("cam0_mclk_4mA", "camera_pins_cam0_mclk_4ma", "9501", "drive-strength")]
    for label, state, mux, control in states:
        pin = "/pinctrl/" + state
        if names.count(label) != 1:
            raise ValueError(f"ambiguous {label}")
        match(dt, CAM, f"pinctrl-{names.index(label)}", handle(dt, pin), "x")
        if check_output(["fdtget", "-l", dt, pin], text=True).split() != ["pins_cmd_dat"]:
            raise ValueError(f"extra pins in {pin}")
        child = pin + "/pins_cmd_dat"
        match(dt, child, "pinmux", mux, "x")
        match(dt, child, control, "1" if control == "drive-strength" else "", "x")
        if control == "drive-strength":
            props = set(check_output(["fdtget", "-p", dt, child], text=True).split())
            if props != {"drive-strength", "pinmux"}:
                raise ValueError(f"extra controls in {child}")
    for node, addr, size in [(TOP, "10000000", "1000"),
                             ("/apmixed@1000c000", "1000c000", "e00"),
                             ("/gpio@10005000", "10005000", "1000")]:
        match(dt, node, "reg", f"0 {addr} 0 {size}", "x")
    # Clock list includes a zero-cell fixed clock. Decode by provider cells.
    names = get(dt, SEN, "clock-names").split()
    cells = get(dt, SEN, "clocks", "x").split()
    fixed = get(dt, "/__symbols__", "clk26m")
    fixed_handle = handle(dt, fixed)
    match(dt, fixed, "#clock-cells", "0", "x")
    match(dt, fixed, "clock-frequency", "26000000", "u")
    for name in names:
        provider = cells.pop(0)
        idx = None if provider == fixed_handle else cells.pop(0)
        if name in ("TOP_MUX_CAMTG", "TOP_UNIVP_192M_D8"):
            expected = "17" if name == "TOP_MUX_CAMTG" else "99"
            if names.count(name) != 1 or (provider, idx) != (handle(dt, TOP), expected):
                raise ValueError(f"invalid {name} binding")
    if cells or not {"TOP_MUX_CAMTG", "TOP_UNIVP_192M_D8"}.issubset(names):
        raise ValueError("invalid SENINF clock list")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dt", type=Path)
    parser.add_argument("--output", type=Path, help="prepare a copy of the pre-overlay base DTB")
    args = parser.parse_args()
    if args.output:
        if args.output.resolve() == args.dt.resolve():
            parser.error("separate output path required")
        copyfile(args.dt, args.output)
        prepare_base(args.output)
    else:
        check(args.dt)
        print("J10 MAIN I2C2, GPIOs, supplies and CAMTG1 bindings verified")
