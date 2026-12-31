# SPDX-License-Identifier: GPL-2.0-only
"""Run J10 modem host tests and optionally check a merged DTB."""

import subprocess
import sys

from common import DRIVERS, HERE, extract, function, options, run_test, source


def check_layout(args):
    header = source(DRIVERS / "include/mt-plat/mtk_ccci_common.h")
    memory = source(DRIVERS / "ccci_util/ccci_util_md_mem.c")
    code = extract(header, "enum SMEM_USER_ID {", "};") + "};\n"
    code += extract(memory, "#define SMEM_ATTR_MD_NC",
                    "static struct rt_smem_region_lk_fmt *s_smem_hash_tbl")
    code += extract(memory, "struct _smem_layout {", "static u32 cannon_security_offset")
    code += extract(memory, "struct _csmem_item {", "#define CSMEM_LAYOUT_NUM")
    code += extract(memory, "/* AP MD non-cachable memory information */",
                    "static int get_md_smem_layout_tbl_from_lk_tag")
    run_test("layout", code, args)


def check_dtb(dtb):
    def expect(node, key, expected, kind="x"):
        output = subprocess.check_output(
            ["fdtget", "-t", kind, dtb, node, key], text=True
        ).split()
        actual = [int(item, 16) for item in output] if kind == "x" else output
        if actual != expected:
            raise SystemExit(f"{node}/{key} expected {expected}, got {actual}")

    provider = "/j10-md1-power"
    md = "/mddriver"
    ccif = "/ap_ccif0@10209000"
    dpmaif = "/dpmaif@10014000"
    for node in (provider, md, ccif, dpmaif):
        status = subprocess.check_output(
            ["fdtget", "-t", "s", "-d", "okay", dtb, node, "status"], text=True
        ).strip()
        if status not in ("ok", "okay"):
            raise SystemExit(f"{node} is disabled ({status})")
        if node != provider:
            expect(node, "xiaomi,cezanne-ack-modem", [])
    expect(provider, "compatible", ["xiaomi,cezanne-md1-power"], "s")
    phandle = int(subprocess.check_output(["fdtget", "-t", "x", dtb, provider, "phandle"]), 16)
    if phandle in (0, 0xffffffff):
        raise SystemExit("Invalid MD1 provider phandle")
    expect(md, "power-domains", [phandle])
    expect(md, "mediatek,power-flow-config", [0x23])
    expect(md, "mediatek,ap-plat-info", [6885])
    expect(md, "mediatek,md-generation", [6297])
    for node, clocks in ((ccif, [44, 47, 39, 40, 95, 96, 107, 94]), (dpmaif, [105, 56])):
        expect(node, "clocks", [cell for clock in clocks for cell in (phandle, clock)])
    expect(ccif, "clock-names", [
        "infra-ccif-ap", "infra-ccif-md", "infra-ccif1-ap", "infra-ccif1-md",
        "infra-ccif2-ap", "infra-ccif2-md", "infra-ccif4-md", "infra-ccif5-md"
    ], "s")
    expect(dpmaif, "clock-names", ["infra-dpmaif-clk", "infra-dpmaif-blk-clk"], "s")
    print("J10 merged DT: MD, CCIF, DPMAIF, 10 named clocks and provider PASS")


def main():
    args = options(__doc__, dt=True)
    check_layout(args)
    sysfs = source(DRIVERS / "ccci_util/ccci_util_lib_sys.c")
    slots = function(sysfs, "static ssize_t ccci_md_enable_show(")
    slots += function(sysfs, "static ssize_t kcfg_setting_show(")
    run_test("slots", slots, args)
    for script in ("check-power.py", "check-start.py"):
        cmd = [sys.executable, "-B", HERE / script, "--cc", args.cc]
        if args.out is not None:
            cmd.extend(["--out", args.out])
        subprocess.run(cmd, check=True)
    if args.dtb is None:
        print("Merged DT check skipped. Supply --dtb to include it.")
    else:
        check_dtb(args.dtb.resolve())


if __name__ == "__main__":
    main()
