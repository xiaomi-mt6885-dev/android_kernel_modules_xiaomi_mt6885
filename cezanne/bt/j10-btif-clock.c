// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 INFRACFG_AO_BTIF_CG. Gate 112 is shared with the I2C DMA driver. */
#include <linux/clk-provider.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of_address.h>

#define BTIF_ID 29
#define BTIF_GATE BIT(31)
#define CG0_SET 0x80
#define CG0_CLR 0x84
#define CG0_STA 0x90

static void __iomem *infra;
static struct clk_hw btif_hw;

static int btif_on(struct clk_hw *hw)
{
	return !(readl(infra + CG0_STA) & BTIF_GATE);
}

static int btif_enable(struct clk_hw *hw)
{
	u32 val;

	writel(BTIF_GATE, infra + CG0_CLR);
	return readl_poll_timeout_atomic(infra + CG0_STA, val,
					 !(val & BTIF_GATE), 1, 100);
}

static void btif_disable(struct clk_hw *hw)
{
	writel(BTIF_GATE, infra + CG0_SET);
}

static const struct clk_ops btif_ops = {
	.enable = btif_enable,
	.disable = btif_disable,
	.is_enabled = btif_on,
};

static struct clk_hw *btif_get(struct of_phandle_args *spec, void *data)
{
	if (spec->args_count != 1 || spec->args[0] != BTIF_ID)
		return ERR_PTR(-ENOENT);
	return &btif_hw;
}

static int __init btif_clock_init(void)
{
	const struct clk_init_data init = {
		.name = "j10-btif", .ops = &btif_ops, .flags = CLK_IGNORE_UNUSED,
	};
	struct device_node *np;
	struct resource res;
	int ret = -EINVAL;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	np = of_find_node_by_path("/infracfg_ao@10001000");
	if (!np)
		return -ENODEV;
	if (!of_device_is_compatible(np, "mediatek,infracfg_ao") ||
	    of_address_to_resource(np, 0, &res) || res.start != 0x10001000 ||
	    resource_size(&res) < CG0_STA + 4)
		goto out;
	infra = of_iomap(np, 0);
	if (!infra) {
		ret = -ENOMEM;
		goto out;
	}
	btif_hw.init = &init;
	ret = clk_hw_register(NULL, &btif_hw);
	if (ret)
		goto unmap;
	ret = of_clk_add_hw_provider(np, btif_get, NULL);
	if (!ret) {
		pr_info("j10-btif: gate %u registered, enabled=%d\n", BTIF_ID,
			btif_on(&btif_hw));
		goto out;
	}
	clk_hw_unregister(&btif_hw);
unmap:
	iounmap(infra);
out:
	of_node_put(np);
	return ret;
}
module_init(btif_clock_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 BTIF clock");
