#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Stage the pinned v010 DDK sources for an out-of-tree J10 test build."""
import ast
from hashlib import sha256
from pathlib import Path
import shutil
import sys


def stage(src, dest):
    # Hash all C and header files, including the layout and platform config,
    # before generating a Kbuild or applying the J10-specific changes.
    files = sorted([src / "BUILD.bazel", *src.rglob("*.c"), *src.rglob("*.h")])
    digest = sha256()
    for f in files:
        rel = f.relative_to(src)
        if f.resolve() != f or not f.is_file():
            raise ValueError(f"Unexpected source file {rel}")
        digest.update(f"{sha256(f.read_bytes()).hexdigest()}  ./{rel}\n".encode())
    if digest.hexdigest() != "eaea2d1a75ec5778be7a25ac7f1a07d5aeee3dfd19d73781278bad58eb332137":
        raise ValueError("Use the reviewed v010 tree from c56c40f5d")

    # Read literal lists only. The legacy Kbuild in this tree is commented
    # out. The top-level data_link Kbuild selects a different platform.
    fields = {n.targets[0].id: ast.literal_eval(n.value)
              for n in ast.parse((src / "BUILD.bazel").read_text()).body
              if isinstance(n, ast.Assign) and isinstance(n.targets[0], ast.Name)}
    sources = fields["gps_dl_srcs"] + fields["gps_dl_noatf_srcs"] + fields["gps_dl_adie_srcs"]
    dest.mkdir()
    for f in files:
        if f.suffix == ".h" or str(f.relative_to(src)) in sources:
            target = dest / f.relative_to(src)
            target.parent.mkdir(exist_ok=True, parents=True)
            shutil.copyfile(f, target)

    name = "gps_drv_dl_v010"
    lines = [f"obj-m := {name}.o"]
    for source in sources:
        if not (dest / source).is_file():
            raise ValueError(f"Missing source {source}")
        lines.append(f"{name}-y += {Path(source).with_suffix('.o')}")
    for path in fields["gps_dl_include_dirs"]:
        lines.append(f"ccflags-y += -I$(src)/{path}")
    for path in fields["conninfra_include_dirs"]:
        path = Path(path).relative_to("../../../../conninfra")
        lines.append(f"ccflags-y += -I$(CONNINFRA_SRC_FOLDER)/{path}")
    lines.extend(["ccflags-y += -include $(src)/gps_def.h",
                  "ccflags-y += -I$(DEVICE_MODULES_PATH)/drivers/memory/mediatek",
                  "ccflags-y += -I$(DEVICE_MODULES_PATH)/include/linux/soc/mediatek",
                  "ccflags-y += -Wno-error=missing-prototypes"])
    (dest / "Kbuild").write_text("\n".join(lines) + "\n")
    print(f"Verified {len(files)-1} v010 sources and headers, selected {len(sources)} objects")


if __name__ == "__main__":
    stage(Path(sys.argv[1]).resolve(strict=True), Path(sys.argv[2]))
