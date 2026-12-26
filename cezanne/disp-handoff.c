// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cezanne uses the MT6885 4.14 SCPSYS clock binding. The first clock of
 * dispsys_config is SCP_SYS_DIS, not one of its own 55 MMSYS gates.
 * Adopt only a fully live LK domain; do not switch MTCMOS, parents, or
 * bus protection here. The full power driver must replace this bring-up
 * provider before suspend or power transitions can be supported.
 */
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of_address.h>

#define SCP_SYS_DIS 20
#define DIS_PWR_STA BIT(20)
#define DIS_ON_BITS (BIT(0) | BIT(2) | BIT(3)) /* reset released, both ON */
#define DIS_OFF_BITS (BIT(1) | BIT(4) | BIT(8) | BIT(12)) /* ISO, gate, SRAM */
/* clk-mt6885-pg.c: DIS_PROT_STEP1_0 and DIS_PROT_STEP2_{0,1,2}. */
#define MM_PROT (BIT(0) | BIT(1) | BIT(6) | BIT(7) | BIT(8) | BIT(9) | \
		 BIT(10) | BIT(12) | BIT(14) | BIT(15) | BIT(16) | BIT(17) | \
		 BIT(20) | BIT(21) | BIT(24) | BIT(25) | BIT(26) | BIT(27))

static void __iomem *infra, *spm, *top;
struct handoff_state {
	u32 sta, sta2, con, axi, mm, sub, mux;
};

/* Only always-on registers: do not touch the display bus to test power. */
static bool display_ready(struct handoff_state *s)
{
	s->sta = readl(spm + 0x16c);
	s->sta2 = readl(spm + 0x170);
	s->con = readl(spm + 0x350);
	/* Read enable latches. MT6885 does not poll STA1 on release. */
	s->axi = readl(infra + 0x220);
	s->mm = readl(infra + 0x2d0);
	s->sub = readl(infra + 0xbb4);
	s->mux = readl(top + 0x020); /* CLK_CFG_1: disp_sel gate is bit 7 */
	return (s->sta & s->sta2 & DIS_PWR_STA) &&
	       (s->con & (DIS_ON_BITS | DIS_OFF_BITS)) == DIS_ON_BITS &&
	       !(s->axi & BIT(6)) && !(s->mm & MM_PROT) &&
	       !(s->sub & BIT(21)) && !(s->mux & BIT(7));
}

static int disp_status(struct clk_hw *hw)
{
	struct handoff_state s;

	return display_ready(&s);
}

static int disp_check(struct clk_hw *hw)
{
	return disp_status(hw) ? 0 : -EHOSTDOWN;
}

static const struct clk_ops disp_ops = {
	.prepare = disp_check, .enable = disp_check, .is_enabled = disp_status,
};
static struct clk_hw disp_hw;

static struct clk_hw *disp_get(struct of_phandle_args *spec, void *data)
{
	if (spec->args_count != 1)
		return ERR_PTR(-EINVAL);
	return spec->args[0] == SCP_SYS_DIS ? &disp_hw : ERR_PTR(-ENOENT);
}

static int __init disp_handoff_init(void)
{
	const struct clk_init_data init = {
		.name = "cezanne-lk-pg-dis", .ops = &disp_ops,
		.flags = CLK_IGNORE_UNUSED,
	};
	struct device_node *mm_node;
	struct of_phandle_args spec;
	struct handoff_state s;
	struct clk *existing;
	bool ready;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	mm_node = of_find_compatible_node(NULL, NULL, "mediatek,mt6885-mmsys");
	if (!mm_node)
		return -ENODEV;
	ret = of_parse_phandle_with_args(mm_node, "clocks", "#clock-cells", 0, &spec);
	of_node_put(mm_node);
	if (ret)
		return ret;
	ret = -EINVAL;
	if (!of_device_is_compatible(spec.np, "mediatek,scpsys") ||
	    spec.args_count != 1 || spec.args[0] != SCP_SYS_DIS)
		goto put;
	existing = of_clk_get_from_provider(&spec);
	if (!IS_ERR(existing)) {
		clk_put(existing);
		ret = -EEXIST;
		goto put;
	}
	if (PTR_ERR(existing) != -EPROBE_DEFER) {
		ret = PTR_ERR(existing);
		goto put;
	}
	/* Stock scpsys reg indices: INFRACFG_AO, SPM, TOPCKGEN. */
	infra = of_iomap(spec.np, 0);
	spm = of_iomap(spec.np, 1);
	top = of_iomap(spec.np, 2);
	ret = -ENOMEM;
	if (!infra || !spm || !top)
		goto unmap;
	ready = display_ready(&s);
	pr_info("cezanne: PG_DIS handoff ready=%d sta=%#x/%#x con=%#x prot=%#x/%#x/%#x mux=%#x\n",
		ready, s.sta, s.sta2, s.con, s.axi, s.mm, s.sub, s.mux);
	if (!ready) {
		ret = -EHOSTDOWN;
		goto unmap;
	}
	disp_hw.init = &init;
	ret = clk_hw_register(NULL, &disp_hw);
	if (!ret) {
		ret = of_clk_add_hw_provider(spec.np, disp_get, NULL);
		if (!ret)
			goto put;
		clk_hw_unregister(&disp_hw);
	}
unmap:
	if (top)
		iounmap(top);
	if (spm)
		iounmap(spm);
	if (infra)
		iounmap(infra);
put:
	of_node_put(spec.np);
	return ret;
}
module_init(disp_handoff_init);
MODULE_DESCRIPTION("Cezanne validated MT6885 display power handoff");
MODULE_LICENSE("GPL");
