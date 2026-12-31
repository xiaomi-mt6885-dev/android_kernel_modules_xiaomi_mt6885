// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 J10, SCPSYS clock 1. Sequence from clk-mt6885-pg.c.
 * Only the conninfra consumer switches this domain after PMIC bring-up.
 */
#include <linux/clk-provider.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of_address.h>

#define CONN_CON 0x304
#define CONN_STA BIT(1)
#define PWR_RST_B BIT(0)
#define PWR_ISO BIT(1)
#define PWR_ON BIT(2)
#define PWR_ON_2ND BIT(3)
#define PWR_CLK_DIS BIT(4)

static void __iomem *spm, *infra;
static struct clk_hw conn_hw;

static bool power_acked(bool on)
{
	return !!(readl(spm + 0x16c) & CONN_STA) == on &&
	       !!(readl(spm + 0x170) & CONN_STA) == on;
}

static int conn_active(struct clk_hw *hw)
{
	return power_acked(true) &&
	       (readl(spm + CONN_CON) & GENMASK(4, 0)) == (PWR_RST_B | PWR_ON | PWR_ON_2ND) &&
	       !(readl(infra + 0x220) & (BIT(13) | BIT(14))) &&
	       !(readl(infra + 0x710) & BIT(2));
}

static void update_power(u32 clear, u32 set)
{
	writel((readl(spm + CONN_CON) & ~clear) | set, spm + CONN_CON);
}

static int set_protect(bool second, u32 mask, bool enable)
{
	u32 set = second ? 0x714 : 0x2a0;
	u32 status = second ? 0x724 : 0x228;
	u32 latch = second ? 0x710 : 0x220;
	u32 value;

	writel(mask, infra + set + (enable ? 0 : 4));
	if (enable)
		return readl_poll_timeout(infra + status, value,
					  (value & mask) == mask, 5, 20000);
	/* Stock hardware only requires a latch check on release. */
	return readl_poll_timeout(infra + latch, value, !(value & mask), 5, 20000);
}

static void conn_unprepare(struct clk_hw *hw)
{
	bool done;

	writel(0x0b160001, spm);
	if (set_protect(false, BIT(13), true) ||
	    set_protect(false, BIT(14), true) ||
	    set_protect(true, BIT(2), true)) {
		pr_err("cez-conn: protection timed out, keeping power on\n");
		return;
	}
	update_power(0, PWR_ISO);
	update_power(0, PWR_CLK_DIS);
	update_power(PWR_RST_B, 0);
	update_power(PWR_ON, 0);
	update_power(PWR_ON_2ND, 0);
	if (read_poll_timeout(power_acked, done, done, 5, 50000, false, false))
		pr_err("cez-conn: power-down timeout\n");
	else
		pr_info_ratelimited("cez-conn: power off, CON=%#x\n", readl(spm + CONN_CON));
}

static int conn_prepare(struct clk_hw *hw)
{
	bool done;
	int ret;

	if (conn_active(hw))
		return 0;
	if (!power_acked(false) ||
	    (readl(spm + CONN_CON) & GENMASK(4, 0)) != (PWR_CLK_DIS | PWR_ISO))
		return -EBUSY;
	writel(0x0b160001, spm);
	update_power(0, PWR_ON);
	update_power(0, PWR_ON_2ND);
	ret = read_poll_timeout(power_acked, done, done, 5, 50000, false, true);
	if (ret) {
		update_power(PWR_ON, 0);
		update_power(PWR_ON_2ND, 0);
		pr_err("cez-conn: power-up timeout\n");
		return ret;
	}
	update_power(PWR_CLK_DIS, 0);
	update_power(PWR_ISO, 0);
	update_power(0, PWR_RST_B);
	if (set_protect(false, BIT(14), false) ||
	    set_protect(true, BIT(2), false) ||
	    set_protect(false, BIT(13), false) || !conn_active(hw)) {
		pr_err("cez-conn: bus protection release failed\n");
		conn_unprepare(hw);
		return -EIO;
	}
	pr_info_ratelimited("cez-conn: power on, CON=%#x\n", readl(spm + CONN_CON));
	return 0;
}

static const struct clk_ops conn_ops = {
	.prepare = conn_prepare,
	.unprepare = conn_unprepare,
	.is_prepared = conn_active,
};

static struct clk_hw *conn_get(struct of_phandle_args *spec, void *data)
{
	if (spec->args_count != 1 || spec->args[0] != 1)
		return ERR_PTR(-ENOENT);
	return &conn_hw;
}

static int __init conn_clock_init(void)
{
	const struct clk_init_data init = {
		.name = "cezanne-pg-conn", .ops = &conn_ops, .flags = CLK_IGNORE_UNUSED,
	};
	struct device_node *np;
	struct resource r;
	int ret = -EINVAL;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	np = of_find_node_by_path("/scpsys@10001000");
	if (!np)
		return -ENODEV;
	if (!of_device_is_compatible(np, "mediatek,scpsys") ||
	    of_address_to_resource(np, 0, &r) || r.start != 0x10001000 ||
	    resource_size(&r) < 0x1000 || of_address_to_resource(np, 1, &r) ||
	    r.start != 0x10006000 || resource_size(&r) < 0x1000)
		goto out;
	infra = of_iomap(np, 0);
	spm = of_iomap(np, 1);
	ret = -ENOMEM;
	if (!infra || !spm)
		goto unmap;
	conn_hw.init = &init;
	ret = clk_hw_register(NULL, &conn_hw);
	if (ret)
		goto unmap;
	ret = of_clk_add_hw_provider(np, conn_get, NULL);
	if (!ret) {
		pr_info("cez-conn: SCPSYS clock ready, CON=%#x\n", readl(spm + CONN_CON));
		goto out;
	}
	clk_hw_unregister(&conn_hw);
unmap:
	if (spm)
		iounmap(spm);
	if (infra)
		iounmap(infra);
out:
	of_node_put(np);
	return ret;
}
module_init(conn_clock_init);
MODULE_DESCRIPTION("Cezanne MT6885 connectivity power clock");
MODULE_LICENSE("GPL");
