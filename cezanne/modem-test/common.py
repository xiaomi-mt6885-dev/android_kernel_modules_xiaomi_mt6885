# SPDX-License-Identifier: GPL-2.0-only
"""Compile C tests from the current checkout with host-only substitutes."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
DRIVERS = ROOT / "kernel_device_modules-6.12/drivers/misc/mediatek"
ECCCI = DRIVERS / "eccci"


def source(path):
    return path.read_text(encoding="utf-8")


def extract(text, start, stop):
    """Select between source anchors. Fail loudly if the driver changed."""
    try:
        begin = text.index(start)
        end = text.index(stop, begin + len(start))
    except ValueError:
        raise SystemExit(f"Cannot extract driver code between {start!r} and {stop!r}")
    return text[begin:end] + "\n"


def function(text, signature):
    return extract(text, signature, "\n}") + "}\n"


def options(description, dt=False):
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--out", type=Path, help="Keep generated C and binaries here")
    parser.add_argument("--cc", default=os.environ.get("HOSTCC", "cc"),
                        help="Host C compiler executable (default HOSTCC or cc)")
    if dt:
        parser.add_argument("--dtb", type=Path, help="Check the merged modem-enabled DTB")
    return parser.parse_args()


def run_test(name, code, options):
    template = source(HERE / f"{name}.c.in")
    marker = "/* DRIVER_CODE */"
    if template.count(marker) != 1:
        raise SystemExit(f"Expected one driver marker in {name}.c.in")

    def compile_and_run(directory):
        program = directory / f"test-{name}"
        src = program.with_suffix(".c")
        src.write_text(template.replace(marker, code), encoding="utf-8")
        flags = ["-std=gnu11", "-O1", "-g", "-fsanitize=undefined",
                 "-fno-sanitize-recover=undefined", "-Werror=implicit-function-declaration"]
        subprocess.run([options.cc, *flags, "-o", program, src], check=True)
        subprocess.run([program], check=True)

    if options.out is None:
        with tempfile.TemporaryDirectory(prefix="j10-md-") as directory:
            compile_and_run(Path(directory))
    else:
        options.out.mkdir(parents=True, exist_ok=True)
        compile_and_run(options.out.resolve())
