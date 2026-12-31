#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Validate the merged J10 camera supplies and remove a shared touch reset state."""
import argparse
from pathlib import Path
from shutil import copyfile
import subprocess

FAN = "/i2c7@11D03000/onsemi,ldo@35"
TOUCH = "/i2c0@11015000/gt9896@5d"
PIN = "/pinctrl/reset_active@gpio134"
CAM = "/kd_camera_hw1@1a004000"
AF = "/camera_af_hw_node"
CONSUMERS = [(CAM, "cam1_vcamd"), (CAM, "cam4_vcamd"), (CAM, "cam0_vcamd"),
             (CAM, "cam4_vcama"), (CAM, "cam0_vcama"), (AF, "vcamtaf"), (AF, "vcamwaf")]


def check(dt):
    def get(node, prop, fmt="s"):
        return subprocess.check_output(["fdtget", "-t", fmt, str(dt), node, prop], text=True).strip()

    def expect(value, wanted):
        if value != wanted:
            raise ValueError(f"unexpected J10 layout, got {value!r}, expected {wanted!r}")

    expect(get("/", "compatible").split()[0], "xiaomi,cezanne")
    expect(get("/aliases", "i2c7"), FAN.rsplit("/", 1)[0])
    expect(get(FAN, "compatible"), "onsemi,fan53870")
    expect(get(FAN, "reg", "x"), "35")
    expect(get(FAN, "status"), "okay")
    children = subprocess.check_output(["fdtget", "-l", str(dt), FAN], text=True).splitlines()
    expect(len(children), 7)
    for idx, (consumer, supply) in enumerate(CONSUMERS):
        child = f"{FAN}/on,fan53870@{idx}"
        expect(get(child, "regulator-name"), f"fan53870-l{idx+1}")
        expect(get(child, "offset", "hu"), str(idx))
        expect(get(consumer, supply + "-supply", "x"), get(child, "phandle", "x"))
        limits = [528000, 1504000] if idx < 2 else [1500000, 3400000]
        expect([int(get(child, f"regulator-{bound}-microvolt", "u")) for bound in ("min", "max")], limits)
        expect(int(get(child, "init-voltage", "u")), [1150000, 1200000][idx] if idx < 2 else 2800000)

    properties = subprocess.check_output(["fdtget", "-p", str(dt), FAN], text=True).splitlines()
    pinprops = {p for p in properties if p.startswith("pinctrl-")}
    if not pinprops:
        return False
    expect(pinprops, {"pinctrl-0", "pinctrl-names"})
    expect(get(FAN, "pinctrl-names"), "default")
    shared = get(FAN, "pinctrl-0", "x")
    expect(get(PIN, "phandle", "x"), shared)
    expect(get(PIN + "/pins_cmd_dat", "pinmux", "x"), "1400")
    expect(get(TOUCH, "goodix,reset-gpio", "x").split()[1], "14")
    if shared not in get(TOUCH, "pinctrl-0", "x").split():
        raise ValueError("touch does not own this pinctrl state")
    return True


def patch(dt):
    """Use only after merging the board overlay, on the staged DTB."""
    if check(dt):
        subprocess.run(["fdtput", "-d", str(dt), FAN, "pinctrl-0", "pinctrl-names"], check=True)
        if check(dt):
            raise ValueError("FAN pinctrl still present")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dt", type=Path)
    parser.add_argument("--output", type=Path, help="save a checked DTB copy without shared pinctrl")
    args = parser.parse_args()
    shared = check(args.dt)
    print("FAN53870 supplies verified. Shared Goodix reset =", shared)
    if args.output:
        if args.dt.resolve() == args.output.resolve():
            parser.error("supply a separate output file")
        copyfile(args.dt, args.output)
        patch(args.output)
        print("Validated", args.output)
    elif shared:
        parser.exit(2, "Refusing the shared GPIO20 mapping. Use --output to create a corrected copy.\n")
