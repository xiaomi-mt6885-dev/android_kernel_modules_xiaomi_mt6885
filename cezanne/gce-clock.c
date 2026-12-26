// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 INFRA_SW_CG_0: IDs and bit positions from clk-mt6885.c. */
#include <linux/clk-provider.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regmap.h>

struct gce_gate {
	struct clk_hw hw;
	const char *name;
	u32 id;
	u32 mask;
};

static struct regmap *infra;
static struct gce_gate gates[] = {
	{ .name = "cezanne-gce-d", .id = 10, .mask = BIT(8) },
	{ .name = "cezanne-gce-m", .id = 11, .mask = BIT(9) },
	{ .name = "cezanne-gce-timer", .id = 27, .mask = BIT(27) },
};

static int gate_status(struct clk_hw *hw)
{
	u32 val;
	int ret = regmap_read(infra, 0x90, &val);

	return ret ? ret : !(val & container_of(hw, struct gce_gate, hw)->mask);
}

static int gate_on(struct clk_hw *hw)
{
	int ret = regmap_write(infra, 0x84, container_of(hw, struct gce_gate, hw)->mask);

	return ret ?: (gate_status(hw) == 1 ? 0 : -EIO);
}

/* Leave boot firmware clocks enabled until the full infra provider takes over. */
static const struct clk_ops gate_ops = {
	.prepare = gate_on,
	.is_prepared = gate_status,
};

static struct clk_hw *lookup(struct of_phandle_args *spec, void *data)
{
	int i;

	if (spec->args_count != 1)
		return ERR_PTR(-EINVAL);
	for (i = 0; i < ARRAY_SIZE(gates); i++)
		if (spec->args[0] == gates[i].id)
			return &gates[i].hw;
	return ERR_PTR(-ENOENT);
}

static int __init gce_clock_init(void)
{
	struct device_node *np;
	int i, ret;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	np = of_find_compatible_node(NULL, NULL, "mediatek,infracfg_ao");
	if (!np)
		return -ENODEV;
	infra = syscon_node_to_regmap(np);
	if (IS_ERR(infra)) {
		of_node_put(np);
		return PTR_ERR(infra);
	}
	for (i = 0; i < ARRAY_SIZE(gates); i++) {
		struct clk_init_data init = {
			.name = gates[i].name, .ops = &gate_ops,
			.flags = CLK_IGNORE_UNUSED,
		};

		gates[i].hw.init = &init;
		ret = clk_hw_register(NULL, &gates[i].hw);
		if (ret)
			goto fail;
	}
	ret = of_clk_add_hw_provider(np, lookup, NULL);
fail:
	of_node_put(np);
	if (ret)
		while (i--)
			clk_hw_unregister(&gates[i].hw);
	return ret;
}
module_init(gce_clock_init);
MODULE_DESCRIPTION("Cezanne boot GCE clocks");
MODULE_LICENSE("GPL");
