#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Stage the identification probe and the GPL J10 sensor metadata only."""
from pathlib import Path
import argparse


def once(text, marker):
    if text.count(marker) != 1:
        raise ValueError(f"expected exactly one {marker!r}")
    return text.index(marker)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("sensor", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--idle", action="store_true", help="defer identification until first sensor request")
    args = ap.parse_args()
    root = Path(__file__).resolve().parent.parent / "imgsensor"
    src = (root / "j10-imx682.c").read_text()
    # Replace the stand-alone module registration in this build only.
    src = src[:once(src, "/* Synchronous and non-deferrable.")]
    i = once(src, '\tdev_info(dev, "IMX682 ID validated')
    src = src[:i] + "\tj10_main_id = result.id;\n" + src[i:]
    if args.idle:
        marker = "static int __init j10_probe("
        once(src, marker)
        src = src.replace(marker, "static int j10_probe(")
    (args.out / "j10-probe.h").write_text(src)
    text = (args.sensor / "imx682sunnymipiraw_Sensor.c").read_text()
    once(text, "#define DPHY_2LANE 0")
    ranges = [
        ("static struct imgsensor_info_struct imgsensor_info =",
         "static struct imgsensor_struct imgsensor ="),
        ("static struct SENSOR_WINSIZE_INFO_STRUCT imgsensor_winsize_info[9]",
         "static struct SENSOR_VC_INFO_STRUCT SENSOR_VC_INFO[7]"),
        ("static kal_uint32\nget_resolution(",
         "static kal_uint32 control(enum MSDK_SCENARIO_ID_ENUM"),
    ]
    pieces = [text[once(text, begin):once(text, end)] for begin, end in ranges]
    (args.out / "stock-mode.h").write_text(
        "/* SPDX-License-Identifier: GPL-2.0-only */\n#define DPHY_2LANE 0\n"
        + "\n".join(pieces))


if __name__ == "__main__":
    main()
