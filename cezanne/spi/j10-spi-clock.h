/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * MT6885 SPI1 gate for the J10 fingerprint socket. Preserve the shared SPI
 * mux, its parent PLL and the bootloader's original gate state. References:
 * stock clk-mt6885.c (TOP_MUX_SPI, INFRACFG_AO_SPI1_CG, plls) and clk-pll.c.
 */
#include <linux/clk-provider.h>
#include <linux/mfd/syscon.h>
#include <linux/regmap.h>

#define J10_SPI_CFG		0x70
#define J10_SPI_GATE		BIT(6)
#define J10_SPI_SET		0xa4
#define J10_SPI_CLR		0xa8
#define J10_SPI_STA		0xac

struct j10_spi_gate {
	struct clk_hw hw;
	struct regmap *top, *infra, *apmixed;
	unsigned long rate;
	bool restore;
};

static unsigned long j10_spi_rate(struct clk_hw *hw, unsigned long parent)
{
	struct j10_spi_gate *g = container_of(hw, struct j10_spi_gate, hw);
	static const u32 div[] = { 1, 20, 24, 4 };
	u32 cfg, pll, pcw, enabled, selector;
	u64 rate;

	if (regmap_read(g->top, J10_SPI_CFG, &cfg) || (cfg & BIT(31)))
		return 0;
	selector = (cfg >> 24) & 3;
	if (!selector)
		return 26000000;
	pll = selector == 3 ? 0x350 : 0x340;
	if (regmap_read(g->apmixed, pll, &enabled) || !(enabled & BIT(0)) ||
	    regmap_read(g->apmixed, pll + 4, &pcw))
		return 0;
	/* 22-bit PCW, 8 integer bits, post-divider exponent at bit 24. */
	rate = 26000000ULL * (pcw & GENMASK(21, 0));
	return DIV_ROUND_UP_ULL(rate, div[selector] << (14 + ((pcw >> 24) & 7)));
}

static int j10_spi_prepare(struct clk_hw *hw)
{
	struct j10_spi_gate *g = container_of(hw, struct j10_spi_gate, hw);
	u32 val;
	int ret;

	/* ACK caches spi_clk_hz during probe. Do not use stale timing. */
	if (j10_spi_rate(hw, 0) != g->rate)
		return -EIO;
	ret = regmap_read(g->infra, J10_SPI_STA, &val);
	if (ret)
		return ret;
	g->restore = !!(val & J10_SPI_GATE);
	if (!g->restore)
		return 0;
	ret = regmap_write(g->infra, J10_SPI_CLR, J10_SPI_GATE);
	if (ret)
		return ret;
	ret = regmap_read_poll_timeout(g->infra, J10_SPI_STA, val,
				       !(val & J10_SPI_GATE), 5, 1000);
	if (ret)
		regmap_write(g->infra, J10_SPI_SET, J10_SPI_GATE);
	return ret;
}

static void j10_spi_unprepare(struct clk_hw *hw)
{
	struct j10_spi_gate *g = container_of(hw, struct j10_spi_gate, hw);

	if (g->restore && regmap_write(g->infra, J10_SPI_SET, J10_SPI_GATE))
		pr_warn_ratelimited("j10-spi1: failed to restore gate\n");
}

static const struct clk_ops j10_spi_ops = {
	.prepare = j10_spi_prepare,
	.unprepare = j10_spi_unprepare,
	.recalc_rate = j10_spi_rate,
};

static struct clk *j10_spi_clock(struct device *dev)
{
	const struct clk_init_data init = {
		.name = "j10-spi1", .ops = &j10_spi_ops, .flags = CLK_IGNORE_UNUSED,
	};
	struct j10_spi_gate *g;
	struct of_phandle_args args;
	int ret;

	ret = of_parse_phandle_with_args(dev->of_node, "clocks", "#clock-cells", 2, &args);
	if (ret)
		return ERR_PTR(ret);
	if (args.args_count != 1 || args.args[0] != 59 ||
	    !of_device_is_compatible(args.np, "mediatek,infracfg_ao")) {
		of_node_put(args.np);
		return ERR_PTR(-EINVAL);
	}
	g = devm_kzalloc(dev, sizeof(*g), GFP_KERNEL);
	if (!g) {
		of_node_put(args.np);
		return ERR_PTR(-ENOMEM);
	}
	g->infra = syscon_node_to_regmap(args.np);
	of_node_put(args.np);
	if (IS_ERR(g->infra))
		return ERR_CAST(g->infra);
	g->top = syscon_regmap_lookup_by_compatible("mediatek,topckgen");
	if (IS_ERR(g->top))
		return ERR_CAST(g->top);
	g->apmixed = syscon_regmap_lookup_by_compatible("mediatek,apmixed");
	if (IS_ERR(g->apmixed))
		return ERR_CAST(g->apmixed);
	g->rate = j10_spi_rate(&g->hw, 0);
	if (!g->rate)
		return ERR_PTR(-EHOSTDOWN);
	g->hw.init = &init;
	ret = devm_clk_hw_register(dev, &g->hw);
	if (ret)
		return ERR_PTR(ret);
	dev_info(dev, "J10 SPI1 inherited rate %lu Hz\n", g->rate);
	return devm_clk_hw_get_clk(dev, &g->hw, "spi-clk");
}
