#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Keep the stock J10 FAN53870 and Goodix reset pins distinct across DT merges."""
import argparse
from pathlib import Path
from shutil import copyfile
import subprocess

FAN = "/i2c7@11D03000/onsemi,ldo@35"
TOUCH = "/i2c0@11015000/gt9896@5d"
STOCK_PIN = "/pinctrl/reset_active@gpio134"
PIN = "/pinctrl/j10-fan53870-reset"
TOUCH_PIN = "/pinctrl/reset_active"
BUS = FAN.rsplit("/", 1)[0]
CAM = "/kd_camera_hw1@1a004000"
AF = "/camera_af_hw_node"
CONSUMERS = [(CAM, "cam1_vcamd"), (CAM, "cam4_vcamd"), (CAM, "cam0_vcamd"),
             (CAM, "cam4_vcama"), (CAM, "cam0_vcama"), (AF, "vcamtaf"), (AF, "vcamwaf")]


def get(dt, node, prop, fmt="s"):
    return subprocess.check_output(["fdtget", "-t", fmt, dt, node, prop], text=True).strip()


def names(dt, node, kind="-l"):
    return set(subprocess.check_output(["fdtget", kind, dt, node], text=True).splitlines())


def expect(value, wanted):
    if value != wanted:
        raise ValueError(f"unexpected J10 layout, got {value!r}, expected {wanted!r}")


def verify_pin(dt, state, mux):
    child = state + "/pins_cmd_dat"
    expect(names(dt, state), {"pins_cmd_dat"})
    expect(names(dt, child, "-p"), {"pinmux", "output-high", "slew-rate"})
    expect(get(dt, child, "pinmux", "x"), mux)
    expect(get(dt, child, "slew-rate", "x"), "1")
    expect(get(dt, child, "output-high", "x"), "")
    handle = get(dt, state, "phandle", "x")
    if len(handle.split()) != 1 or not 0 < int(handle, 16) < 0xffffffff:
        raise ValueError(f"invalid {state} phandle")
    return handle


def verify_fan(dt, state, name):
    expect(get(dt, "/", "compatible").split()[0], "xiaomi,cezanne")
    expect(get(dt, "/aliases", "i2c7"), BUS)
    expect(get(dt, BUS, "compatible"), "mediatek,mt6873-i2c")
    expect(get(dt, BUS, "ch-offset-i2c", "x"), "0")
    expect(get(dt, BUS, "scl-gpio-id", "u"), "124")
    expect(get(dt, BUS, "sda-gpio-id", "u"), "125")
    expect(get(dt, FAN, "compatible"), "onsemi,fan53870")
    expect(get(dt, FAN, "reg", "x"), "35")
    expect(get(dt, FAN, "status"), "okay")
    expect(get(dt, "/__symbols__", "pm_reset_active"), state)
    expect(get(dt, FAN, "pinctrl-names"), name)
    expect({x for x in names(dt, FAN, "-p") if x.startswith("pinctrl-")},
           {"pinctrl-0", "pinctrl-names"})
    handle = verify_pin(dt, state, "8600")
    expect(get(dt, FAN, "pinctrl-0", "x"), handle)
    return handle


def prepare_base(dt):
    """Rename the original GPIO134 state before the J10 overlay creates reset_active."""
    nodes = names(dt, "/pinctrl")
    if any(n.split("@")[0] == "j10-fan53870-reset" for n in nodes):
        raise ValueError("unexpected pre-existing FAN reset state")
    expect({n for n in nodes if n.split("@")[0] == "reset_active"}, {"reset_active@gpio134"})
    expect(names(dt, STOCK_PIN, "-p"), {"phandle"})
    handle = verify_fan(dt, STOCK_PIN, "default")

    def put(kind, node, prop, *values):
        subprocess.run(["fdtput", "-t", kind, dt, node, prop, *values], check=True)

    # fdtput cannot rename. Recreate only the verified single-pin node, keeping
    # the old phandle so the existing FAN reference stays valid in LK as well.
    child = PIN + "/pins_cmd_dat"
    subprocess.run(["fdtput", "-p", "-c", dt, child], check=True)
    put("x", child, "pinmux", "8600")
    put("x", child, "slew-rate", "1")
    put("x", child, "output-high")
    subprocess.run(["fdtput", "-r", dt, STOCK_PIN], check=True)
    put("x", PIN, "phandle", handle)
    put("s", "/__symbols__", "pm_reset_active", PIN)
    # Select this state under the I2C adapter lock, after validating the DT.
    put("s", FAN, "pinctrl-names", "active")
    expect(verify_fan(dt, PIN, "active"), handle)


def check(dt):
    """Check the actual merged tree. A shared or missing reset is an error."""
    fan = verify_fan(dt, PIN, "active")
    expect(get(dt, BUS, "clock-frequency", "u"), "400000")
    expect(get(dt, "/__symbols__", "ctp_ts_reset_active"), TOUCH_PIN)
    expect({n for n in names(dt, "/pinctrl") if n.split("@")[0] == "reset_active"},
           {"reset_active"})
    touch = verify_pin(dt, TOUCH_PIN, "1400")
    gpio = get(dt, "/pinctrl", "phandle", "x")
    for prop in ("goodix,reset-gpio", "reset-gpios"):
        expect(get(dt, TOUCH, prop, "x"), f"{gpio} 14 0")
    irq = get(dt, "/pinctrl/int_active", "phandle", "x")
    expect(get(dt, "/pinctrl/int_active/pins_cmd_dat", "pinmux", "x"), "1500")
    expect(get(dt, TOUCH, "pinctrl-0", "x"), f"{irq} {touch}")
    if len({irq, touch, fan}) != 3:
        raise ValueError("Goodix IRQ, Goodix reset and FAN reset must be distinct")
    expect(get(dt, CAM, "cam4_enable_sensor"), "hi1337sunny_mipi_raw")
    children = subprocess.check_output(["fdtget", "-l", str(dt), FAN], text=True).splitlines()
    expect(len(children), 7)
    for idx, (consumer, supply) in enumerate(CONSUMERS):
        child = f"{FAN}/on,fan53870@{idx}"
        expect(get(dt, child, "regulator-name"), f"fan53870-l{idx+1}")
        expect(get(dt, child, "offset", "hu"), str(idx))
        expect(get(dt, consumer, supply + "-supply", "x"), get(dt, child, "phandle", "x"))
        limits = [528000, 1504000] if idx < 2 else [1500000, 3400000]
        expect([int(get(dt, child, f"regulator-{bound}-microvolt", "u")) for bound in ("min", "max")], limits)
        expect(int(get(dt, child, "init-voltage", "u")), [1150000, 1200000][idx] if idx < 2 else 2800000)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dt", type=Path)
    parser.add_argument("--output", type=Path, help="prepare a copy of the pre-overlay J10 base DTB")
    args = parser.parse_args()
    if args.output:
        if args.dt.resolve() == args.output.resolve():
            parser.error("supply a separate output file")
        copyfile(args.dt, args.output)
        prepare_base(args.output)
        print("Prepared FAN reset on GPIO134 in", args.output)
    else:
        check(args.dt)
        print("FAN53870 GPIO134, Goodix GPIO20, I2C7 and seven supplies verified")
