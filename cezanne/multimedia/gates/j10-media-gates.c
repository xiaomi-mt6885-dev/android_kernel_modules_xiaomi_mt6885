// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 camera, image and video CCF leaf clocks. Opt-in by bank. */
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include "gate.h"

struct aperture {
	void __iomem *spm;
	void __iomem *cg;
};

struct leaf {
	struct clk_hw hw;
	struct gate_state state;
};

static unsigned int spm_read(struct aperture *a, unsigned int offset)
{
	return readl(a->spm + offset);
}

static unsigned int cg_read(struct aperture *a, unsigned int offset)
{
	return readl(a->cg + offset);
}

static void cg_write(struct aperture *a, unsigned int offset, unsigned int bits)
{
	writel(bits, a->cg + offset);
}

static int j10_enable(struct clk_hw *hw)
{
	return gate_start(&container_of(hw, struct leaf, hw)->state);
}

static void j10_disable(struct clk_hw *hw)
{
	struct gate_state *g = &container_of(hw, struct leaf, hw)->state;
	int ret = gate_stop(g);

	if (ret)
		pr_warn_ratelimited("%s disable error %d\n", g->spec->name, ret);
}

/* No is_enabled hook. Unsolicited debugfs reads on an off island are unsafe. */
static const struct clk_ops ops = {
	.enable = j10_enable,
	.disable = j10_disable,
};

static bool valid_node(struct device_node *np, const char *compat,
		       u32 base, u32 size)
{
	struct resource r;

	return np && of_device_is_available(np) && of_device_is_compatible(np, compat) &&
	       !of_address_to_resource(np, 0, &r) && r.start == base &&
	       resource_size(&r) == size;
}

static void put_parent(void *data)
{
	clk_put(data);
}

static struct clk_hw *parent_clock(struct device *dev, const struct bank *b)
{
	struct of_phandle_args spec;
	struct clk *clk;
	int ret;

	ret = of_parse_phandle_with_args(dev->of_node, "xiaomi,top-mux",
					 "#clock-cells", 0, &spec);
	if (ret)
		return ERR_PTR(ret);
	if (spec.args_count != 1 || spec.args[0] != b->parent ||
	    !valid_node(spec.np, "mediatek,topckgen", 0x10000000, SZ_4K)) {
		of_node_put(spec.np);
		return ERR_PTR(-EINVAL);
	}
	clk = of_clk_get_from_provider(&spec);
	of_node_put(spec.np);
	if (IS_ERR(clk))
		return ERR_CAST(clk);
	ret = devm_add_action_or_reset(dev, put_parent, clk);
	if (ret)
		return ERR_PTR(ret);
	return __clk_get_hw(clk);
}

static int j10_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node, *spm;
	struct of_phandle_args check = { .np = np, .args_count = 1, .args = { 1 } };
	struct clk_hw_onecell_data *data;
	const struct clk_hw *parent;
	const struct bank *b;
	struct aperture *a;
	struct resource r;
	struct clk *clk;
	unsigned int i, count;
	u32 cells;
	int ret;

	if (!of_device_is_compatible(of_root, "xiaomi,cezanne") ||
	    !of_device_is_compatible(of_root, "mediatek,mt6885"))
		return -ENODEV;
	for (i = 0; i < ARRAY_SIZE(banks); i++) {
		b = &banks[i];
		if (valid_node(np, b->compatible, b->base, b->size))
			break;
	}
	if (i == ARRAY_SIZE(banks) || of_property_read_u32(np, "#clock-cells", &cells) ||
	    cells != 1 || of_property_present(np, "iommus") ||
	    of_property_present(np, "power-domains"))
		return -EINVAL;
	clk = of_clk_get_from_provider(&check);
	if (!IS_ERR(clk)) {
		clk_put(clk);
		return -EBUSY;
	}
	if (PTR_ERR(clk) != -EPROBE_DEFER)
		return PTR_ERR(clk);
	parent = parent_clock(dev, b);
	if (IS_ERR_OR_NULL(parent))
		return dev_err_probe(dev, parent ? PTR_ERR(parent) : -ENODEV,
				     "TOPCKGEN mux %u unavailable\n", b->parent);
	a = devm_kzalloc(dev, sizeof(*a), GFP_KERNEL);
	if (!a)
		return -ENOMEM;
	spm = of_find_compatible_node(NULL, NULL, "mediatek,sleep");
	ret = valid_node(spm, "mediatek,sleep", 0x10006000, SZ_4K) ? 0 : -EINVAL;
	of_node_put(spm);
	if (ret)
		return ret;
	a->spm = devm_ioremap(dev, 0x10006000, SZ_4K);
	if (!a->spm)
		return -ENOMEM;
	/* Claim only the gate window. The CAM resource also covers SENINF. */
	r = (struct resource)DEFINE_RES_MEM(b->base, b->parent == 57 ? 0x208 : 12);
	a->cg = devm_ioremap_resource(dev, &r);
	if (IS_ERR(a->cg))
		return PTR_ERR(a->cg);
	count = ARRAY_SIZE(b->gate);
	data = devm_kzalloc(dev, struct_size(data, hws, count), GFP_KERNEL);
	if (!data)
		return -ENOMEM;
	data->num = count;
	for (i = 0; i < count; i++) {
		const struct gate_spec *spec = &b->gate[i];
		struct clk_init_data init = {
			.name = spec->name,
			.ops = &ops,
			.parent_hws = &parent,
			.num_parents = 1,
			.flags = CLK_IGNORE_UNUSED,
		};
		struct leaf *leaf;

		if (!spec->name) {
			data->hws[i] = ERR_PTR(-ENOENT);
			continue;
		}
		leaf = devm_kzalloc(dev, sizeof(*leaf), GFP_KERNEL);
		if (!leaf)
			return -ENOMEM;
		leaf->hw.init = &init;
		leaf->state.regs = a;
		leaf->state.spec = spec;
		leaf->state.bank = b;
		ret = devm_clk_hw_register(dev, &leaf->hw);
		if (ret)
			return ret;
		data->hws[i] = &leaf->hw;
	}
	return devm_of_clk_add_hw_provider(dev, of_clk_hw_onecell_get, data);
}

static const struct of_device_id j10_match[] = {
	{ .compatible = "xiaomi,j10-media-gates" },
	{}
};
static struct platform_driver j10_driver = {
	.driver = {
		.name = "j10-media-gates",
		.of_match_table = j10_match,
		.suppress_bind_attrs = true,
	},
	.probe = j10_probe,
};
module_platform_driver(j10_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MT6885 J10 camera, ISP, IPE and codec CCF gates");
