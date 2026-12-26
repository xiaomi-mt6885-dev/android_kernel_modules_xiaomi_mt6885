// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 LK hand-off. Preserve PLL parents and keep boot-critical gates
 * running until the full clock provider takes over in a later build.
 * Source: clk-mt6885.c, infracfg_ao_module_sw_cg_{2,3}_regs.
 */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/mfd/syscon.h>
#include <linux/regmap.h>

static int __init early_init(void)
{
	struct regmap *infra;
	u32 cg2, cg3;
	const u32 ufs = GENMASK(13, 11) | GENMASK(30, 28);
	const u32 usb = BIT(1) | BIT(31);
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	infra = syscon_regmap_lookup_by_compatible("mediatek,infracfg_ao");
	if (IS_ERR(infra))
		return PTR_ERR(infra);
	ret = regmap_write(infra, 0xa8, ufs | usb);
	if (!ret)
		ret = regmap_write(infra, 0xc4, BIT(5));
	if (!ret)
		ret = regmap_read(infra, 0xac, &cg2);
	if (!ret)
		ret = regmap_read(infra, 0xc8, &cg3);
	if (ret)
		return ret;
	pr_notice("cezanne: infra CG2=%#x CG3=%#x\n", cg2, cg3);
	return ((cg2 & (ufs | usb)) || (cg3 & BIT(5))) ? -EIO : 0;
}
module_init(early_init);
MODULE_DESCRIPTION("Cezanne MT6885 boot storage and USB clock gates");
MODULE_LICENSE("GPL");
