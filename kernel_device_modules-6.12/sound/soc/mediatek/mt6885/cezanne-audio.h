/* SPDX-License-Identifier: GPL-2.0-only */
#include <linux/iopoll.h>
#include <linux/of_address.h>

/* Legacy MT6885 scpsys has no ACK genpd provider. Keep AUDIO powered
 * for the lifetime of the boot, as with the early display handoff.
 */
static int cezanne_audio_power(struct mtk_base_afe *afe)
{
	struct device_node *np = of_find_node_by_path("/scpsys@10001000");
	void __iomem *infra, *spm, *top, *con;
	u32 v;
	int ret = -ENODEV;

	if (!np)
		return ret;
	infra = of_iomap(np, 0);
	spm = of_iomap(np, 1);
	top = of_iomap(np, 2);
	of_node_put(np);
	if (!infra || !spm || !top)
		goto out;

	/* Ungate audio_sel and aud_intbus_sel, preserving parents. */
	writel(BIT(31), top + 0x88);
	writel(BIT(7), top + 0x98);
	writel(BIT(0) | BIT(1), top + 8);
	writel(BIT(25), infra + 0x8c);
	writel(BIT(4), infra + 0xa8);
	ret = readl_poll_timeout(infra + 0xac, v, !(v & BIT(4)) &&
		!(readl(infra + 0x94) & BIT(25)) &&
		!(readl(top + 0x80) & BIT(31)) &&
		!(readl(top + 0x90) & BIT(7)), 10, 50000);
	if (ret)
		goto out;
	con = spm + 0x354;
	writel(readl(con) | BIT(2), con);
	writel(readl(con) | BIT(3), con);
	ret = readl_poll_timeout(spm + 0x16c, v, (v & BIT(21)) &&
		(readl(spm + 0x170) & BIT(21)), 10, 50000);
	if (ret)
		goto out;
	writel(readl(con) & ~BIT(4), con);
	writel(readl(con) & ~BIT(1), con);
	writel(readl(con) | BIT(0), con);
	writel(readl(con) & ~BIT(8), con);
	ret = readl_poll_timeout(con, v, (v & 0x111f) == 0xd, 10, 50000);
	if (ret)
		goto out;
	writel(BIT(4), infra + 0x718);
	ret = readl_poll_timeout(infra + 0x724, v, !(v & BIT(4)), 10, 50000);
	if (ret)
		goto out;
	writel(readl(afe->base_addr) & ~BIT(2), afe->base_addr);
	ret = readl_poll_timeout(afe->base_addr, v, !(v & BIT(2)), 10, 50000);
	if (!ret) {
		/* MT6885 AUDIO_TOP_CON1.I2S3_BCLK_SW_CG */
		writel(readl(afe->base_addr + 4) & ~BIT(6), afe->base_addr + 4);
		ret = readl_poll_timeout(afe->base_addr + 4, v, !(v & BIT(6)), 10, 50000);
	}
out:
	dev_info(afe->dev, "cezanne AUDIO power result=%d\n", ret);
	if (top)
		iounmap(top);
	if (spm)
		iounmap(spm);
	if (infra)
		iounmap(infra);
	return ret;
}
