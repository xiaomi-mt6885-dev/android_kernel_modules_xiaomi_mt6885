// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 IIC_WRAP_E/S and AP DMA, following clk-mt6885.c gate polarity. */
#include <linux/clk-provider.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regmap.h>

struct bus_gate {
	struct clk_hw hw;
	const char *node, *name;
	u32 id, bit;
	struct regmap *map;
};
static struct bus_gate gates[] = {
	{ .node = "mediatek,imp_iic_wrap_n", .name = "cez-i2c5", .id = 1, .bit = 0 },
	{ .node = "mediatek,imp_iic_wrap_c", .name = "cez-i2c0", .id = 1, .bit = 0 },
	{ .node = "mediatek,imp_iic_wrap_s", .name = "cez-i2c7", .id = 4, .bit = 3 },
	{ .node = "mediatek,imp_iic_wrap_e", .name = "cez-i2c9", .id = 2, .bit = 1 },
	{ .node = "mediatek,infracfg_ao", .name = "cez-apdma", .id = 112 },
};
static struct regmap *infra, *top;

static int ungate(struct regmap *map, u32 clr, u32 sta, u32 mask)
{
	u32 val;
	int ret = regmap_write(map, clr, mask);

	if (ret)
		return ret;
	return regmap_read_poll_timeout(map, sta, val, !(val & mask), 1, 1000);
}

static int bus_prepare(struct clk_hw *hw)
{
	struct bus_gate *g = container_of(hw, struct bus_gate, hw);
	int ret;

	if (g->map == infra) {
		ret = ungate(infra, 0x8c, 0x94, BIT(18));
		return ret ?: ungate(infra, 0xd4, 0xd8, BIT(31));
	}
	ret = ungate(infra, 0x84, 0x90, BIT(11));
	return ret ?: ungate(g->map, 0xe04, 0xe00, BIT(g->bit));
}

static unsigned long bus_rate(struct clk_hw *hw, unsigned long parent)
{
	static const unsigned long rates[] = { 26000000, 68250000, 124800000, 0 };
	u32 val;

	if (regmap_read(top, 0xb0, &val) || (val & BIT(15)))
		return 0;
	return rates[(val >> 8) & 3];
}

static const struct clk_ops bus_ops = { .prepare = bus_prepare, .recalc_rate = bus_rate };
static const struct clk_ops dma_ops = { .prepare = bus_prepare };

static struct clk_hw *get_gate(struct of_phandle_args *spec, void *data)
{
	struct bus_gate *g = data;

	if (spec->args_count != 1 || spec->args[0] != g->id)
		return ERR_PTR(-ENOENT);
	return &g->hw;
}

static int __init bus_init(void)
{
	struct device_node *nodes[ARRAY_SIZE(gates)] = {};
	int i, ret;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	top = syscon_regmap_lookup_by_compatible("mediatek,topckgen");
	infra = syscon_regmap_lookup_by_compatible("mediatek,infracfg_ao");
	if (IS_ERR(top) || IS_ERR(infra) || !bus_rate(NULL, 0))
		return -ENODEV;
	pr_info("cez-i2c: parent rate %lu\n", bus_rate(NULL, 0));
	for (i = 0; i < ARRAY_SIZE(gates); ++i) {
		struct bus_gate *g = &gates[i];
		struct clk_init_data init = {
			.name = g->name, .flags = CLK_IGNORE_UNUSED,
			.ops = g->id == 112 ? &dma_ops : &bus_ops,
		};

		ret = -ENODEV;
		nodes[i] = of_find_compatible_node(NULL, NULL, g->node);
		if (!nodes[i])
			goto fail;
		g->map = syscon_node_to_regmap(nodes[i]);
		if (IS_ERR(g->map))
			goto fail;
		g->hw.init = &init;
		ret = clk_hw_register(NULL, &g->hw);
		if (ret)
			goto fail;
		ret = of_clk_add_hw_provider(nodes[i], get_gate, g);
		if (ret) {
			clk_hw_unregister(&g->hw);
			goto fail;
		}
	}
	while (i--)
		of_node_put(nodes[i]);
	return 0;
fail:
	of_node_put(nodes[i]);
	while (i--) {
		of_clk_del_provider(nodes[i]);
		clk_hw_unregister(&gates[i].hw);
		of_node_put(nodes[i]);
	}
	return ret;
}
module_init(bus_init);
MODULE_DESCRIPTION("Cezanne I2C0, I2C5, I2C7 and I2C9 boot clocks");
MODULE_LICENSE("GPL");
