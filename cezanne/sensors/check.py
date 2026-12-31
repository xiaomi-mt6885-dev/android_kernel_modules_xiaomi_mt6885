#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check J10 SCP DT and run the staged driver logic against host mocks."""
import argparse
import os
from pathlib import Path
import subprocess

src = Path(__file__).resolve().parent
root = src.parents[2]
p = argparse.ArgumentParser()
p.add_argument("dtb", type=Path)
p.add_argument("--require-supply", action="store_true",
               help="Require the dedicated J10 MT6359P SSHUB request")
p.add_argument("--out", type=Path, default=Path(os.environ.get("SENSORS_OUT", root / "out/j10-069/sensors076")))
args = p.parse_args()
build = args.out / "build"


def read(node, key, kind="x"):
    return subprocess.check_output(
        ["fdtget", "-t", kind, args.dtb, node, key], text=True
    ).strip()


def require(ok, description):
    if not ok:
        raise ValueError(description)


rmem = "/reserved-memory/reserve-memory-scp_share"
require({"xiaomi,cezanne", "mediatek,mt6885"} <= set(read("/", "compatible", "s").split()), "wrong board")
require(read(rmem, "compatible", "s") == "mediatek,reserve-memory-scp_share", "wrong reserved region")
require(read(rmem, "size") == "0 300000", "unexpected SCP region size")
require(read(rmem, "alignment") == "0 1000000", "unexpected SCP alignment")
require(read(rmem, "alloc-ranges") == "0 50000000 0 40000000", "unexpected SCP window")
props = subprocess.check_output(["fdtget", "-p", args.dtb, rmem], text=True).split()
require("no-map" in props and not {"reg", "reusable"}.intersection(props), "unexpected SCP mapping")
require(read("/scp@10700000", "core_0", "s") == "enable", "SCP core 0 disabled")
require(read("/scp@10700000", "status", "s") == "okay", "SCP disabled")
require(read("/scp@10700000", "interrupt-names", "s").split() ==
        ["ipc0", "ipc1", *(f"mbox{i}" for i in range(5))], "SCP mailbox layout")
scp = "/scp@10700000"
require(read(scp, "scp_sramSize") == "180000", "wrong SCP image size")
names = read(scp, "reg-names", "s").split()
reg = [int(x, 16) for x in read(scp, "reg").split()]
require(len(reg) == len(names) * 4 and len(set(names)) == len(names), "bad SCP register layout")
resources = dict(zip(names, zip(*[iter(reg)] * 4)))
require(read(scp, "compatible", "s") == "mediatek,scp", "wrong SCP generation")
require(read(scp, "interrupts").split() ==
        [v for i in range(7) for v in ("0", f"{0x1b2+i:x}", "4")], "unexpected GIC lines or trigger")
for name, base, size in (("scp_sram_base", 0x10500000, 0x180000),
                         ("scp_cfgreg", 0x10724000, 4096), ("scp_clkreg", 0x10721000, 4096),
                         ("scp_cfgreg_core0", 0x10730000, 4096), ("scp_cfgreg_core1", 0x10740000, 4096)):
    require(resources.get(name) == (0, base, 0, size), f"unexpected {name}")
for i in range(5):
    base = 0x107fb000 + 0x1000 * i
    for part, delta, length in (("base", 0, 256), ("set", 0x100, 4), ("clr", 0x10c, 4)):
        key = f"mbox{i}_{part}"
        require(resources.get(key) == (0, base + delta, 0, length), f"unexpected {key}")
top, ref, dvfs = "/topckgen@10000000", "/clocks/clk26m", "/scp_dvfs"
require(read(ref, "clock-frequency", "u") == "26000000", "unexpected reference rate")
t = read(top, "phandle")
clocks = [t, "3", read(ref, "phandle")]
for i in (101, 86, 85, 106, 77, 82, 98):
    clocks.extend((t, f"{i:x}"))
require(read(dvfs, "clocks").split() == clocks, "unexpected SCP clock parents")
require(read(dvfs, "clock-names", "s").split() ==
        ["clk_mux", *(f"clk_pll_{i}" for i in range(8))], "unexpected clock names")
gpio = "/gpio@10005000"
for node, base in ((gpio, 0x10005000), ("/scpsys@10001000", 0x10001000), (top, 0x10000000)):
    require(read(node, "reg").split()[:4] == ["0", f"{base:x}", "0", "1000"], f"wrong window {node}")
analog = "/apmixed@1000c000"
require("mediatek,apmixed" in read(analog, "compatible", "s").split(), "wrong APMIXED")
require(read(analog, "reg") == "0 1000c000 0 e00", "wrong APMIXED window")
pins = read(gpio, "gpio_init_default", "u").split()
require(len(pins) % 7 == 0 and [pins[i+1] for i in range(0, len(pins), 7) if pins[i] == "195"] == ["1"],
        "wrong GPIO195 VREQ mode")
require(read("/pwrap@10026000/mt6359-pmic", "compatible", "s") == "mediatek,mt6359-pmic", "wrong PMIC")
block = "/pwrap@10026000/mt6359-pmic/mt6359regulator"
rail = block + "/buck-vcore-sshub"
supply = "vcore-sshub-supply"
has_supply = supply in subprocess.check_output(["fdtget", "-p", args.dtb, scp], text=True).split()
has_rail = "buck-vcore-sshub" in subprocess.check_output(["fdtget", "-l", args.dtb, block], text=True).split()
if args.require_supply or has_supply or has_rail:
    require(has_supply and has_rail, "missing SSHUB supply or regulator")
    require(read(block, "compatible", "s") == "mediatek,mt6359p-regulator", "wrong SSHUB regulator")
    props = set(subprocess.check_output(["fdtget", "-p", args.dtb, rail], text=True).split())
    require(props == {"regulator-name", "regulator-min-microvolt", "regulator-max-microvolt", "phandle"},
            "unexpected SSHUB properties")
    handle = read(rail, "phandle")
    require(0 < int(handle, 16) < 0xffffffff and read(scp, supply) == handle, "wrong SSHUB phandle")
    require(read(rail, "regulator-name", "s") == "vcore_sshub" and
            read(rail, "regulator-min-microvolt", "u") == "400000" and
            read(rail, "regulator-max-microvolt", "u") == "1193750", "wrong SSHUB constraints")
    print("Dedicated SSHUB supply verified", flush=True)
print("Cezanne SCP no-map reservation, MMIO, GIC, clocks, GPIO195 and PMIC verified", flush=True)

# Guard the separation of the read-only driver and the transient rail test.
for stem in ("platform", "power-test"):
    ko = (args.out / "ko" / f"j10-scp-{stem}.ko").resolve()
    for key in ("depends", "alias"):
        require(not subprocess.check_output(["modinfo", "-F", key, ko], text=True).strip(),
                f"unexpected {stem} module {key}")
    versions = subprocess.check_output(["modprobe", "--dump-modversions", ko], text=True).splitlines()
    imports = {line.split()[1] for line in versions}
    require("regmap_read" in imports, f"missing {stem} PMIC read")
    forbidden = ("smccc", "arm_smccc", "clk_", "irq", "write_mmio", "rwmmio_write", "rwmmio_post_write")
    require(not any(word in name for name in imports for word in forbidden), f"unsafe {stem} import")
    changes = {i for i in imports if "regulator_" in i or i.startswith("regmap_")} - {"regmap_read"}
    expected = {"devm_regulator_get_exclusive", "devm_regulator_put", "regmap_update_bits_base",
                "regulator_disable", "regulator_enable", "regulator_get_voltage", "regulator_is_enabled",
                "regulator_list_voltage", "regulator_set_voltage"} if stem == "power-test" else set()
    require(changes == expected, f"unexpected {stem} PMIC imports: {changes ^ expected}")
print("Standalone platform and power-test module imports verified", flush=True)

owner_ko = (args.out / "ko/j10-scp-owner.ko").resolve()
deps = subprocess.check_output(["modinfo", "-F", "depends", owner_ko], text=True).strip()
require(set(deps.split(",")) == {"j10-nanohub", "j10-scp-core"}, "unexpected owner dependencies")
require(not subprocess.check_output(["modinfo", "-F", "alias", owner_ko], text=True).strip(),
        "owner must never autoload")
require(read("/gpufreq", "compatible", "s") == "mediatek,gpufreq", "wrong GPU probe owner")
owner = (build / "j10-scp-owner.c").read_text()
owner = (owner[owner.index("struct j10_owner {"):owner.index("static void drop_ref(")] +
         owner[owner.index("static int owner_prepare("):owner.index("static const struct dev_pm_ops")])
ownertest = (src / "owner-host.c.in").read_text().replace("@OWNER@", owner)
hf = (build / "hf_manager.c").read_text()
mem = (build / "j10-scp-memory.c").read_text()
test = (src / "host.c.in").read_text()
# Execute the actual patched READY branch, preceding the copy_to_user.
i = hf.index("struct hf_device *device;", hf.index("case HF_MANAGER_REQUEST_READY_STATUS:"))
j = hf.index("if (copy_to_user", i)
test = test.replace("@READY@", hf[i:j])
i = hf.index("for (i = 0; i < device->support_size;", hf.index("int hf_manager_create("))
j = hf.index("INIT_LIST_HEAD(&manager->list);", i)
k = hf.index("out_err:", j)
end = hf.index("kfree(manager);", k)
test = test.replace("@REGISTER@", hf[i:j] + "return 0;\n" + hf[k:end] + "return err;")
i = mem.index('#include "j10-scp-memory.h"')
j = mem.index("module_init(")
test = test.replace("@MEMORY@", mem[i:j])
hub = (build / "j10-scp-hub.c").read_text()
hub = hub[hub.index('#include "j10-scp-hub.h"'):]
hubtest = (src / "hub-host.c.in").read_text().replace("@HUB@", hub)
core = (build / "j10-scp-core.c").read_text()
# Stub platform discovery and devres only. Run the actual transport and core together.
core = core.replace('#include "j10-scp-dt.h"', "").replace('#include "j10-scp-power.h"', "")
core = (core[core.index('#include "j10-scp-core.h"'):core.index("static int map_shared(")] +
        "static int prepare_platform(void);\n" + core[core.index("static int drop_platform("):])
coretest = (src / "core-host.c.in").read_text().replace("@HUB@", hub).replace("@CORE@", core)
coretest = coretest.replace("@METER@", (src / "meter-test.c.in").read_text())
coretest = coretest.replace("@METER_CASES@", (src / "meter-cases.c.in").read_text())
nano = (build / "j10-nanohub.c").read_text()
nano = nano[nano.index('#include "j10-nanohub.h"'):]
comms = (build / "comms.c").read_text()
reference = comms[comms.index("static const u32 crc_table"):comms.index("static inline size_t pad")]
header = (build / "hf_manager.h").read_text()
hfdev = header[header.index("struct sensor_info {"):header.index("struct hf_core {")]
hfdev += header[header.index("struct hf_device {"):header.index("struct hf_client_fifo {")]
nanotest = ((src / "nano-host.c.in").read_text().replace("@NANO@", nano)
            .replace("@REF@", reference).replace("@HFDEV@", hfdev))
power = (build / "j10-scp-checks.h").read_text()
power = (power[power.index("#define SCP_PMRC_CON1"):power.index("static inline u32 j10_vreq_mode")] +
         power[power.index("static inline int j10_pmic_read"):power.index("static inline bool firmware_node")] +
         '#include "j10-scp-power.h"')
powertest = (src / "power-host.c.in").read_text().replace("@POWER@", power)
probetest = (src / "probe-host.c.in").read_text().replace("@PROBE@", (src / "hf-probe.c").read_text())
for name, body in (("probe-host", probetest), ("owner-host", ownertest), ("power-host", powertest), ("host", test),
                   ("hub-host", hubtest), ("core-host", coretest), ("nano-host", nanotest)):
    host = args.out / (name + ".c")
    host.write_text(body)
    exe = args.out / name
    subprocess.run([os.environ.get("HOSTCC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-O1", "-g", "-no-pie", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-pthread", "-I", build, host, "-o", exe], check=True)
    subprocess.run([exe], check=True, timeout=10)
