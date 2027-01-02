#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the GPS binding on temporary copies of a J10 base tree and overlay."""
from pathlib import Path
from shutil import copyfile
import subprocess as sp
import sys
from tempfile import TemporaryDirectory

from dt import GPS, POOL, check, get, prepare_base


def reject(fn, path, *mutation):
    sp.check_call(["fdtput", "-t", "x", path, *mutation])
    before = path.read_bytes()
    try:
        fn(path)
    except ValueError:
        if before != path.read_bytes():
            raise AssertionError(f"Changed invalid DT {mutation}")
        return
    raise AssertionError(f"Accepted invalid DT {mutation}")


def run(base, overlay, folder):
    tree, merged, bad = (folder / name for name in ("test.dtb", "merged.dtb", "bad.dtb"))
    copyfile(base, tree)
    for n, key in ((GPS, "memory-region"), (POOL, "phandle")):
        if key in sp.check_output(["fdtget", "-p", tree, n], text=True).split():
            sp.check_call(["fdtput", "-d", tree, n, key])
    for mutation in [
            ("/", "#address-cells", "1"), ("/reserved-memory", "#size-cells", "1"),
            ("/reserved-memory", "ranges", "0"), (POOL, "linux,cma-default"),
            (POOL, "linux,dma-default"), (POOL, "no-map", "1"),
            (POOL, "size", "0", "80000"), (POOL, "alignment", "0", "1000"),
            (POOL, "reg", "0", "0", "0", "100000"), (POOL, "reusable"),
            (POOL, "alloc-ranges", "0", "0", "0", "80000000"),
            (GPS, "b13b14-status-addr", "10003304"),
            (GPS, "emi-addr", "0"), (GPS, "emi-size", "100000"),
            (GPS, "memory-region", "1")]:
        reject(prepare_base, copyfile(tree, bad), *mutation)
    prepare_base(tree)
    reject(prepare_base, copyfile(tree, bad), GPS, "memory-region", "1")
    reject(prepare_base, copyfile(tree, bad), POOL, "phandle", "0")
    before = tree.read_bytes()
    prepare_base(tree)
    if before != tree.read_bytes():
        raise AssertionError("GPS preparation is not idempotent")
    sp.check_call(["fdtoverlay", "-i", tree, "-o", merged, overlay])
    check(merged)
    for mutation in [
            (GPS, "memory-region", get(merged, "/reserved-memory/consys-reserve-memory", "phandle")),
            (GPS, "memory-region", get(merged, POOL, "phandle"), "0"),
            (GPS, "b13b14-status-addr", "0"),
            (GPS, "interrupts", "0", "17f", "4"), (GPS, "reg", "0", "0"),
            (GPS, "pinctrl-1", get(merged, GPS, "pinctrl-2"))]:
        reject(check, copyfile(merged, bad), *mutation)
    print("PASS GPS memory, overlay, four registers, seven IRQs, L1/L5 pins and 23 invalid trees")


if __name__ == "__main__":
    with TemporaryDirectory() as tmp:
        run(Path(sys.argv[1]), Path(sys.argv[2]), Path(tmp))
