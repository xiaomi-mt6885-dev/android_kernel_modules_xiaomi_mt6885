// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne MT6885 MMSYS gate numbers follow the original LK device tree. */
#include <linux/clk-provider.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/mfd/syscon.h>
#include <linux/regmap.h>

static void __iomem *spm;
static struct regmap *mm;
static struct mm_gate {
	struct clk_hw hw;
	char name[24];
	u32 sta;
	u32 mask;
} gates[55];

static bool display_on(void)
{
	return readl(spm + 0x16c) & readl(spm + 0x170) & BIT(20);
}

static int mm_status(struct clk_hw *hw)
{
	struct mm_gate *g = container_of(hw, struct mm_gate, hw);
	u32 val;

	if (!display_on() || regmap_read(mm, g->sta, &val))
		return 0;
	return !(val & g->mask);
}

static int mm_prepare(struct clk_hw *hw)
{
	struct mm_gate *g = container_of(hw, struct mm_gate, hw);
	int ret;

	if (!display_on())
		return -EHOSTDOWN;
	ret = regmap_write(mm, g->sta + 8, g->mask);
	return ret ?: (mm_status(hw) ? 0 : -EIO);
}

/* Keep the LK scanout running during handoff. */
static const struct clk_ops ops = {
	.prepare = mm_prepare,
	.is_prepared = mm_status,
};

static struct clk_hw *lookup(struct of_phandle_args *spec, void *data)
{
	u32 id = spec->args[0];

	if (spec->args_count != 1 || !id || id > ARRAY_SIZE(gates))
		return ERR_PTR(-EINVAL);
	return &gates[id - 1].hw;
}

static int __init mm_init_clocks(void)
{
	static const u8 bank1[] = { 0, 1, 2, 3, 4, 5, 8, 9, 10, 11, 12, 13,
				   14, 15, 19, 23, 27, 31 };
	static const u8 bank2[] = { 0, 8, 16, 24, 25 };
	struct device_node *np;
	int i = 0, ret;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	np = of_find_compatible_node(NULL, NULL, "mediatek,sleep");
	if (!np)
		return -ENODEV;
	spm = of_iomap(np, 0);
	of_node_put(np);
	if (!spm)
		return -ENOMEM;
	np = of_find_compatible_node(NULL, NULL, "mediatek,dispsys_config");
	if (!np) {
		ret = -ENODEV;
		goto fail;
	}
	mm = syscon_node_to_regmap(np);
	if (IS_ERR(mm)) {
		ret = PTR_ERR(mm);
		pr_err("cezanne: MMSYS syscon unavailable: %d\n", ret);
		goto fail;
	}
	pr_info("cezanne: LK display power=%d\n", display_on());
	for (; i < ARRAY_SIZE(gates); ++i) {
		struct mm_gate *g = &gates[i];
		struct clk_init_data init = {
			.name = g->name, .ops = &ops, .flags = CLK_IGNORE_UNUSED,
		};

		snprintf(g->name, sizeof(g->name), "cezanne-mm-%d", i + 1);
		g->sta = i < 32 ? 0x100 : i < 50 ? 0x110 : 0x1a0;
		g->mask = BIT(i < 32 ? i : i < 50 ? bank1[i - 32] : bank2[i - 50]);
		g->hw.init = &init;
		ret = clk_hw_register(NULL, &g->hw);
		if (ret)
			goto fail;
	}
	ret = of_clk_add_hw_provider(np, lookup, NULL);
fail:
	of_node_put(np);
	if (ret) {
		while (i--)
			clk_hw_unregister(&gates[i].hw);
		iounmap(spm);
	}
	return ret;
}
module_init(mm_init_clocks);
MODULE_DESCRIPTION("Cezanne MT6885 MMSYS boot gates");
MODULE_LICENSE("GPL");
