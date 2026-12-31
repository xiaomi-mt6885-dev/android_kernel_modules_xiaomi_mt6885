#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Test a staged J10 base and its unmodified overlay, in a temporary directory."""
import argparse
from pathlib import Path
from shutil import copyfile
import subprocess
from tempfile import TemporaryDirectory

import fan_dt as fan


def rejected(fn, dt, label):
    try:
        fn(dt)
    except (ValueError, subprocess.CalledProcessError):
        return
    raise AssertionError(f"accepted invalid mapping: {label}")


def exercise(base, overlay, tmp):
    modified, merged, bad = (tmp / s for s in ("base.dtb", "merged.dtb", "negative.dtb"))
    stock = fan.STOCK_PIN + "/pins_cmd_dat"
    reset = fan.PIN + "/pins_cmd_dat"
    touch = fan.TOUCH_PIN + "/pins_cmd_dat"

    copyfile(base, modified)
    handle = fan.get(base, fan.FAN, "pinctrl-0", "x")
    fan.prepare_base(modified)
    fan.expect(fan.get(modified, fan.FAN, "pinctrl-0", "x"), handle)
    subprocess.run(["fdtoverlay", "-i", modified, "-o", merged, overlay], check=True)
    fan.check(merged)
    fan.expect(fan.get(merged, fan.FAN, "pinctrl-0", "x"), handle)
    touch_ref = fan.get(merged, fan.TOUCH_PIN, "phandle", "x")
    irq = fan.get(merged, "/pinctrl/int_active", "phandle", "x")

    def fail_cases(src, check, cases):
        for kind, node, prop, *values in cases:
            copyfile(src, bad)
            subprocess.run(["fdtput", "-t", kind, bad, node, prop, *values], check=True)
            rejected(check, bad, f"{node}/{prop}")
        return len(cases)

    count = fail_cases(base, fan.prepare_base, [
        ("x", stock, "pinmux", "1400"),
        ("x", stock, "output-low"),
        ("x", fan.FAN, "pinctrl-0", "1"),
        ("x", fan.BUS, "ch-offset-i2c", "100"),
    ])
    count += fail_cases(merged, fan.check, [
        ("x", reset, "pinmux", "1400"),
        ("x", reset, "output-low"),
        ("x", touch, "pinmux", "8600"),
        ("x", fan.TOUCH, "pinctrl-0", irq, handle),
        ("x", fan.TOUCH, "pinctrl-0", touch_ref, irq),
        ("x", fan.TOUCH, "reset-gpios", "2", "86", "0"),
        ("x", fan.FAN, "pinctrl-0", touch_ref),
        ("s", fan.FAN, "pinctrl-names", "default"),
        ("x", fan.FAN, "reg", "36"),
        ("u", fan.BUS, "clock-frequency", "1000000"),
        ("s", fan.CAM, "cam4_enable_sensor", "unknown"),
        ("x", fan.CAM, "cam4_vcamd-supply", handle),
    ])
    print(f"FAN53870: preserved GPIO134 phandle 0x{handle}, Goodix GPIO20 0x{touch_ref}, "
          f"rejected {count} invalid DTs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path, help="prepared ACK base before prepare_base()")
    parser.add_argument("overlay", type=Path, help="original J10 overlay")
    args = parser.parse_args()
    with TemporaryDirectory() as name:
        exercise(args.base, args.overlay, Path(name))
