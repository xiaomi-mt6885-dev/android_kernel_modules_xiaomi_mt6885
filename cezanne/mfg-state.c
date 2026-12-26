// SPDX-License-Identifier: GPL-2.0-only
/* Snapshot always-on MT6885 SPM registers, never access a gated GPU. */
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of_address.h>

static int __init mfg_state_init(void)
{
	struct device_node *np;
	struct of_phandle_args spec;
	void __iomem *spm;
	int i, ret;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	np = of_find_node_by_path("/gpufreq");
	if (!np)
		return -ENODEV;
	ret = of_parse_phandle_with_args(np, "clocks", "#clock-cells", 4, &spec);
	of_node_put(np);
	if (ret)
		return ret;
	if (spec.args_count != 1 || spec.args[0] != 2) {
		of_node_put(spec.np);
		return -EINVAL;
	}
	spm = of_iomap(spec.np, 1);
	of_node_put(spec.np);
	if (!spm)
		return -ENOMEM;
	pr_info("cezanne-mfg: status=%#x/%#x\n", readl(spm + 0x16c), readl(spm + 0x170));
	for (i = 0; i < 7; ++i)
		pr_info("cezanne-mfg: MFG%d=%#x\n", i, readl(spm + 0x308 + 4 * i));
	iounmap(spm);
	return 0;
}
static void __exit mfg_state_exit(void) {}
module_init(mfg_state_init);
module_exit(mfg_state_exit);
MODULE_DESCRIPTION("MT6885 MFG domain snapshot");
MODULE_LICENSE("GPL");
