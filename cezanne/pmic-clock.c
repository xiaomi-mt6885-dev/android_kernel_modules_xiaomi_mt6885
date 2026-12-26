// SPDX-License-Identifier: GPL-2.0-only
/* MT6885: retain firmware PMIC clock selections. No parent or rate changes. */
#include <linux/clk-provider.h>
#include <linux/module.h>
#include <linux/mfd/syscon.h>
#include <linux/of.h>
#include <linux/regmap.h>

struct pmic_gate {
	struct clk_hw hw;
	const char *name;
	unsigned int id, offset, mask;
	struct regmap *map;
};
static struct pmic_gate gates[] = {
	{ .name = "cez-pmic-tmr", .id = 2, .offset = 0x90, .mask = BIT(0) },
	{ .name = "cez-pmic-ap", .id = 3, .offset = 0x90, .mask = BIT(1) },
	{ .name = "cez-pwrap-sel", .id = 34, .offset = 0x90, .mask = BIT(15) },
	{ .name = "cez-spmi-sel", .id = 65, .offset = 0x110, .mask = BIT(7) },
	{ .name = "cez-osc-d10", .id = 141 },
};

static int check_gate(struct clk_hw *hw)
{
	struct pmic_gate *gate = container_of(hw, struct pmic_gate, hw);
	u32 val;
	int ret;

	if (!gate->mask)
		return 0; /* fixed divider */
	ret = regmap_read(gate->map, gate->offset, &val);
	if (ret)
		return ret;
	if (val & gate->mask) {
		pr_warn("cezanne: %s gated (%#x)\n", gate->name, val);
		return -EHOSTDOWN;
	}
	return 0;
}
static const struct clk_ops ops = { .prepare = check_gate };

static struct clk_hw *lookup(struct of_phandle_args *spec, void *map)
{
	int i;

	if (spec->args_count != 1)
		return ERR_PTR(-EINVAL);
	for (i = 0; i < ARRAY_SIZE(gates); i++)
		if (gates[i].map == map && gates[i].id == spec->args[0])
			return &gates[i].hw;
	return ERR_PTR(-ENOENT);
}

static int __init pmic_clock_init(void)
{
	struct device_node *infra, *top;
	struct regmap *im, *tm;
	int i, ret = -ENODEV;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	infra = of_find_compatible_node(NULL, NULL, "mediatek,infracfg_ao");
	top = of_find_compatible_node(NULL, NULL, "mediatek,topckgen");
	if (!infra || !top)
		goto put;
	im = syscon_node_to_regmap(infra);
	tm = syscon_node_to_regmap(top);
	if (IS_ERR(im) || IS_ERR(tm))
		goto put;
	for (i = 0; i < ARRAY_SIZE(gates); i++) {
		struct clk_init_data init = {
			.name = gates[i].name, .ops = &ops, .flags = CLK_IGNORE_UNUSED,
		};

		gates[i].map = i < 2 ? im : tm;
		gates[i].hw.init = &init;
		ret = check_gate(&gates[i].hw);
		if (ret)
			goto fail;
		ret = clk_hw_register(NULL, &gates[i].hw);
		if (ret)
			goto fail;
	}
	ret = of_clk_add_hw_provider(top, lookup, tm);
	if (ret)
		goto fail;
	ret = of_clk_add_hw_provider(infra, lookup, im);
	if (!ret)
		goto put;
	of_clk_del_provider(top);
fail:
	while (i--)
		clk_hw_unregister(&gates[i].hw);
put:
	of_node_put(top);
	of_node_put(infra);
	return ret;
}
module_init(pmic_clock_init);
MODULE_DESCRIPTION("Cezanne PMIC boot clock handoff");
MODULE_LICENSE("GPL");
