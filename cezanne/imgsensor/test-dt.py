#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check DT guards against accidental J10 pin, supply and address changes."""
import argparse
from pathlib import Path
from shutil import copyfile
from subprocess import check_call
from tempfile import TemporaryDirectory

import imgsensor_dt as j10


def rejected(fn, dt):
    try:
        fn(dt)
    except ValueError:
        return
    raise AssertionError(f"{fn.__name__} unexpectedly accepted a modified DTB")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("merged", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    dt = args.merged
    j10.check(dt)
    gpio = j10.handle(dt, "/pinctrl")
    names = j10.get(dt, j10.CAM, "pinctrl-names").split()
    rules = [
        (j10.CAM, "cam0_enable_sensor", "s", "s5k3t2sunny_mipi_raw"),
        (j10.CAM, "cam0-reset-gpios", "x", f"{gpio} 86 0"),
        (j10.CAM, "cam0-pdn-gpios", "x", f"{gpio} 85 1"),
        (j10.CAM, "cam0_vcama-supply", "x", j10.handle(dt, j10.IO)),
        (j10.CAM, "cam0_vcamd-supply", "x", j10.handle(dt, j10.FAN + "/on,fan53870@4")),
        (j10.CAM, "cam0_vcamio-supply", "x", j10.handle(dt, j10.FAN + "/on,fan53870@2")),
        (j10.IO, "regulator-compatible", "s", "ldo-vio18"),
        (j10.IO, "regulator-min-microvolt", "u", "1900000"),
        (j10.BUS, "ch-offset-i2c", "x", "200"),
        (j10.BUS, "scl-gpio-id", "u", "142"),
        (j10.BUS, "clock-frequency", "u", "1000000"),
        (j10.BUS + "/camera_main@34", "reg", "x", "1a"),
        (j10.CAM, f"pinctrl-{names.index('cam0_rst0')}", "x", gpio),
        ("/pinctrl/camera_pins_cam0_mclk_4ma/pins_cmd_dat", "pinmux", "x", "9601"),
        ("/pinctrl/camera_pins_cam0_mclk_off/pins_cmd_dat", "drive-strength", "x", "3"),
        (j10.TOP, "reg", "x", "0 10001000 0 1000"),
        (j10.SEN, "clock-names", "s", j10.get(dt, j10.SEN, "clock-names")
         .replace("TOP_MUX_CAMTG ", "TOP_MUX_CAMTG2 ")),
    ]
    with TemporaryDirectory(dir=args.out) as temp:
        work = Path(temp) / "mutated.dtb"
        for node, prop, kind, val in rules:
            copyfile(dt, work)
            check_call(["fdtput", "-t", kind, work, node, prop, *val.split()])
            rejected(j10.check, work)
            if prop in ("cam0-reset-gpios", "cam0-pdn-gpios", "regulator-compatible"):
                original = work.read_bytes()
                rejected(j10.prepare_base, work)
                if original != work.read_bytes():
                    raise AssertionError("modified conflicting DT")
    print(f"Rejected {len(rules)} conflicting MAIN camera configurations")


if __name__ == "__main__":
    main()
