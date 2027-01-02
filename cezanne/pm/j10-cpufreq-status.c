// SPDX-License-Identifier: GPL-2.0-only
/* J10 read-only frequency snapshot. No clock or DVFS ownership. */
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/sysfs.h>

/*
 * MT6885 cpufreq_v1 prepare_pll_addr() and get_cur_phy_freq().
 * The big cluster sample is the L PLL used by the stock driver, not
 * a measurement of the independent activity of each core.
 */
static const struct {
	const char *name;
	u32 con1, divider;
} j10_clocks[] = {
	{ "LL",  0x20c, 0xa2a0 },
	{ "L",   0x21c, 0xa2a4 },
	{ "CCI", 0x25c, 0xa2e0 },
};

static int j10_resource(const char *path, const char *compat,
			resource_size_t base, resource_size_t size,
			struct resource *r)
{
	struct device_node *np = of_find_node_by_path(path);
	int ret = -ENODEV;

	if (np && of_device_is_available(np) && of_device_is_compatible(np, compat)) {
		ret = of_address_to_resource(np, 0, r);
		if (!ret && (!(r->flags & IORESOURCE_MEM) ||
			     (r->flags & (IORESOURCE_DISABLED | IORESOURCE_UNSET)) ||
			     r->start != base || resource_size(r) != size))
			ret = -EINVAL;
	}
	of_node_put(np);
	return ret;
}

/* Match stock's integer MHz truncation before applying the dividers.
 * Only report a rate with the ARMPLL mux and documented divider values.
 */
static int j10_rate_khz(u32 con1, u32 divider)
{
	u32 dds = con1 & 0x3fffff;
	u32 post = (con1 >> 24) & 7;
	u32 mux = (divider >> 9) & 3;
	u32 div = (divider >> 17) & 31;
	u32 denom = (div >> 3) + 3;
	u32 step = div & 7;
	u32 khz;

	if (mux != 1 || div < 8 || step >= denom || post > 4)
		return -EINVAL;

	/* 8..11, 16..20, 24..29 encode fourths, fifths and sixths. */
	khz = (((dds * 26) >> 14) * 1000) >> post;
	if (!khz)
		return -ERANGE;
	return khz * (denom - step) / denom;
}

static int j10_snapshot(char *buf, const struct kernel_param *kp)
{
	struct resource ap, mcu;
	void __iomem *pll, *cfg;
	unsigned int i;
	int len = 0, ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	ret = j10_resource("/apmixed@1000c000", "mediatek,apmixed",
			   0x1000c000, 0xe00, &ap);
	if (ret)
		return ret;
	ret = j10_resource("/mcucfg@0c530000", "mediatek,mcucfg",
			   0x0c530000, 0x10000, &mcu);
	if (ret)
		return ret;

	/* Both register blocks are shared with clock/DCM drivers. Map only
	 * the two windows examined here, without claiming either device.
	 */
	pll = ioremap(ap.start + 0x20c, 0x54);
	if (!pll)
		return -ENOMEM;
	cfg = ioremap(mcu.start + 0xa2a0, 0x44);
	if (!cfg) {
		iounmap(pll);
		return -ENOMEM;
	}

	for (i = 0; i < ARRAY_SIZE(j10_clocks); i++) {
		void __iomem *p = pll + (j10_clocks[i].con1 - 0x20c);
		void __iomem *d = cfg + (j10_clocks[i].divider - 0xa2a0);
		u32 con1 = readl(p), div = readl(d);
		int rate;

		/* A changing sample is inconclusive. Never poll for stability. */
		if (readl(p) != con1 || readl(d) != div) {
			len += sysfs_emit_at(buf, len, "%s changing\n",
					     j10_clocks[i].name);
			continue;
		}

		rate = j10_rate_khz(con1, div);
		len += sysfs_emit_at(buf, len, "%s con1=%08x div=%08x ",
				     j10_clocks[i].name, con1, div);
		if (rate < 0)
			len += sysfs_emit_at(buf, len, "khz=unknown\n");
		else
			len += sysfs_emit_at(buf, len, "khz=%d\n", rate);
	}
	iounmap(cfg);
	iounmap(pll);
	return len;
}

static int j10_reject_set(const char *value, const struct kernel_param *kp)
{
	return -EPERM;
}

static const struct kernel_param_ops j10_snapshot_ops = {
	.get = j10_snapshot,
	.set = j10_reject_set,
};
module_param_cb(snapshot, &j10_snapshot_ops, NULL, 0400);
MODULE_PARM_DESC(snapshot, "Read the MT6885 LL, L and CCI PLL settings once");

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 read-only CPU clock snapshot");
