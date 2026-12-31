// SPDX-License-Identifier: GPL-2.0-only
/* J10 MT6885 clock gates and MD1 domain, from clk-mt6885{,-pg}.c. */
#define pr_fmt(fmt) "cez-md: " fmt
#include <linux/clk-provider.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/pm_domain.h>
#include <linux/regmap.h>

static struct regmap *infra, *spm;

struct md_gate {
	struct clk_hw hw;
	const char *name;
	u16 id, set, status;
	u32 mask;
};

#define MD_GATE(_id, _name, _set, _status, _bit) \
	{ .name = "j10-" _name, .id = _id, .set = _set, .status = _status, .mask = BIT(_bit) }
static struct md_gate gates[] = {
	MD_GATE(39, "ccif1-ap", 0x88, 0x94, 12),
	MD_GATE(40, "ccif1-md", 0x88, 0x94, 13),
	MD_GATE(44, "ccif-ap", 0x88, 0x94, 23),
	MD_GATE(47, "ccif-md", 0x88, 0x94, 26),
	MD_GATE(56, "dpmaif-blk", 0xa4, 0xac, 3),
	MD_GATE(94, "ccif5-md", 0xc0, 0xc8, 10),
	MD_GATE(95, "ccif2-ap", 0xc0, 0xc8, 16),
	MD_GATE(96, "ccif2-md", 0xc0, 0xc8, 17),
	MD_GATE(105, "dpmaif", 0xc0, 0xc8, 26),
	MD_GATE(107, "ccif4-md", 0xc0, 0xc8, 29),
};

static int gate_status(struct clk_hw *hw)
{
	struct md_gate *g = container_of(hw, struct md_gate, hw);
	u32 val;
	int ret = regmap_read(infra, g->status, &val);

	return ret ?: !(val & g->mask);
}

static int gate_prepare(struct clk_hw *hw)
{
	struct md_gate *g = container_of(hw, struct md_gate, hw);
	int ret = regmap_write(infra, g->set + 4, g->mask);

	return ret ?: (gate_status(hw) == 1 ? 0 : -EIO);
}

static void gate_unprepare(struct clk_hw *hw)
{
	struct md_gate *g = container_of(hw, struct md_gate, hw);

	if (regmap_write(infra, g->set, g->mask) || gate_status(hw))
		pr_err("cannot disable %s\n", g->name);
}

static const struct clk_ops md_clk_ops = {
	.prepare = gate_prepare,
	.unprepare = gate_unprepare,
	.is_prepared = gate_status,
};

static struct clk_hw *md_clock_lookup(struct of_phandle_args *spec, void *data)
{
	unsigned int i;

	if (spec->args_count != 1)
		return ERR_PTR(-EINVAL);
	for (i = 0; i < ARRAY_SIZE(gates); i++)
		if (spec->args[0] == gates[i].id)
			return &gates[i].hw;
	return ERR_PTR(-ENOENT);
}

static const struct md_protect {
	u16 set, ack;
	u32 mask;
} protect[] = {
	{ 0x2a0, 0x228, BIT(7) },
	{ 0xb84, 0xb90, BIT(10) | BIT(21) | BIT(29) },
	{ 0xbb8, 0xbc4, BIT(6) | BIT(7) },
};

static int release_protect(void)
{
	static const u8 release_order[] = { 1, 2, 0 };
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(release_order); i++) {
		const struct md_protect *p = &protect[release_order[i]];

		ret = regmap_write(infra, p->set + 4, p->mask);
		if (ret)
			return ret;
	}
	return 0;
}

static int md_power_off(struct generic_pm_domain *pd)
{
	u32 val;
	unsigned int i;
	int ret;

	/* Preserve the LK domain until its sole consumer has attached. */
	if (!pd->device_count)
		return -EBUSY;
	ret = regmap_write(spm, 0, 0x0b160001);
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(protect); i++) {
		const struct md_protect *p = &protect[i];

		ret = regmap_write(infra, p->set, p->mask);
		if (!ret)
			ret = regmap_read_poll_timeout(infra, p->ack, val,
					(val & p->mask) == p->mask, 10, 50000);
		if (ret) {
			pr_err("MD1 protect step %u failed %d\n", i, ret);
			release_protect();
			return ret;
		}
	}
	ret = regmap_clear_bits(spm, 0x300, BIT(2));
	if (!ret)
		ret = regmap_read_poll_timeout(spm, 0x16c, val, !(val & BIT(0)), 10, 50000);
	if (ret) {
		pr_err("MD1 power-off failed %d, keeping bus protection\n", ret);
		return ret;
	}
	ret = regmap_set_bits(spm, 0x398, BIT(0));
	if (!ret)
		ret = regmap_set_bits(spm, 0x398, BIT(1));
	if (!ret)
		ret = regmap_clear_bits(spm, 0x300, BIT(0));
	pr_info("MD1 off result %d\n", ret);
	return ret;
}

static int md_power_on(struct generic_pm_domain *pd)
{
	u32 val;
	int ret;

	ret = regmap_write(spm, 0, 0x0b160001);
	if (!ret)
		ret = regmap_clear_bits(spm, 0x398, BIT(0));
	if (!ret)
		ret = regmap_clear_bits(spm, 0x398, BIT(1));
	if (!ret)
		ret = regmap_set_bits(spm, 0x300, BIT(0));
	if (!ret)
		ret = regmap_set_bits(spm, 0x300, BIT(2));
	if (!ret)
		ret = regmap_read_poll_timeout(spm, 0x16c, val, val & BIT(0), 10, 50000);
	if (!ret)
		ret = release_protect();
	pr_info("MD1 on result %d\n", ret);
	return ret;
}

static struct generic_pm_domain md_domain = {
	.name = "j10-md1",
	.power_on = md_power_on,
	.power_off = md_power_off,
};

static int __init md_power_init(void)
{
	struct device_node *np, *md;
	unsigned int i;
	u32 status;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	md = of_find_node_by_path("/mddriver");
	if (!md || !of_property_read_bool(md, "xiaomi,cezanne-ack-modem")) {
		of_node_put(md);
		return -ENODEV;
	}
	np = of_parse_phandle(md, "power-domains", 0);
	infra = syscon_regmap_lookup_by_phandle(md, "ccci-infracfg");
	spm = syscon_regmap_lookup_by_phandle(md, "ccci-spmsleep");
	of_node_put(md);
	if (!np || !of_device_is_compatible(np, "xiaomi,cezanne-md1-power") ||
	    IS_ERR(infra) || IS_ERR(spm)) {
		ret = -ENODEV;
		goto out;
	}
	/* Only take over the active LK domain. Never bootstrap a cold modem. */
	ret = regmap_read(spm, 0x16c, &status);
	if (ret || !(status & BIT(0))) {
		ret = ret ?: -EHOSTDOWN;
		goto out;
	}
	for (i = 0; i < ARRAY_SIZE(gates); i++) {
		struct clk_init_data init = {
			.name = gates[i].name, .ops = &md_clk_ops,
			.flags = CLK_IGNORE_UNUSED,
		};

		gates[i].hw.init = &init;
		ret = clk_hw_register(NULL, &gates[i].hw);
		if (ret)
			goto clocks;
	}
	ret = of_clk_add_hw_provider(np, md_clock_lookup, NULL);
	if (ret)
		goto clocks;
	ret = pm_genpd_init(&md_domain, NULL, false);
	if (ret)
		goto provider;
	ret = of_genpd_add_provider_simple(np, &md_domain);
	if (ret) {
		pm_genpd_remove(&md_domain);
		goto provider;
	}
	pr_info("registered MD1 domain and %u clocks\n", i);
	goto out;
provider:
	of_clk_del_provider(np);
clocks:
	while (i--)
		clk_hw_unregister(&gates[i].hw);
out:
	of_node_put(np);
	return ret;
}
module_init(md_power_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 MD1 clock and power domain provider");
