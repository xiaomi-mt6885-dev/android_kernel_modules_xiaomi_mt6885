// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 boot-only power sequence from clk-mt6885-pg.c. Hold until reset. */
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>

/* Boot only, before Mali or other clock consumers are registered. */
static unsigned int boot_khz;
module_param(boot_khz, uint, 0444);

static unsigned int mfg_meter(void __iomem *top)
{
	u32 dbg, misc, v, count = 0;
	int i;

	if (readl(top + 0x220))
		return 0;
	dbg = readl(top + 0x17c);
	misc = readl(top + 0x140);
	/* MT6885 CKGEN 22 = mfg_sel, divider 4, reference 26 MHz. */
	writel((dbg & 0xffffc0fc) | (22 << 8) | 1, top + 0x17c);
	writel((misc & 0xffffff) | (3 << 24), top + 0x140);
	for (i = 0; i < 2; i++) {
		writel(0x1000, top + 0x220);
		writel(0x1010, top + 0x220);
		if (!readl_poll_timeout_atomic(top + 0x220, v, !(v & 0x10), 5, 500))
			count = readl(top + 0x224) & 0xffff;
		writel(0, top + 0x220);
		if (count)
			break;
	}
	writel(dbg, top + 0x17c);
	writel(misc, top + 0x140);
	return count * 26000 / 256;
}

static bool ready;
module_param(ready, bool, 0444);

static int domain_on(void __iomem *spm, unsigned int id)
{
	void __iomem *con = spm + 0x308 + id * 4;
	u32 bit = BIT(id + 2), val;
	int ret;

	writel(readl(con) | BIT(2), con);
	writel(readl(con) | BIT(3), con);
	ret = readl_poll_timeout(spm + 0x16c, val,
		(val & bit) && (readl(spm + 0x170) & bit), 10, 50000);
	if (ret)
		goto done;
	writel(readl(con) & ~BIT(4), con);
	writel(readl(con) & ~BIT(1), con);
	writel(readl(con) | BIT(0), con);
	writel(readl(con) & ~BIT(8), con);
	ret = readl_poll_timeout(con, val, (val & 0x111f) == 0xd, 10, 50000);
done:
	pr_info("cez-mfg: MFG%u con=%#x ret=%d\n", id, readl(con), ret);
	return ret;
}

static int unprotect(void __iomem *infra)
{
	static const struct { u16 clear, enable; u32 mask; } seq[] = {
		{ 0x2a4, 0x220, BIT(21) | BIT(22) },
		{ 0x718, 0x710, BIT(7) },
		{ 0xbbc, 0xbb4, BIT(17) | BIT(19) },
		{ 0x2ac, 0x250, GENMASK(21, 19) },
		{ 0x718, 0x710, BIT(5) | BIT(6) },
	};
	unsigned int i;
	u32 val;

	for (i = 0; i < ARRAY_SIZE(seq); i++) {
		writel(seq[i].mask, infra + seq[i].clear);
		if (readl_poll_timeout(infra + seq[i].enable, val,
				       !(val & seq[i].mask), 10, 10000))
			return -ETIMEDOUT;
	}
	return 0;
}

static void __iomem *map_node(struct device *dev, const char *path, int idx)
{
	struct device_node *np = of_find_node_by_path(path);
	struct resource res;
	int ret;

	if (!np)
		return NULL;
	ret = of_address_to_resource(np, idx, &res);
	of_node_put(np);
	if (ret || resource_size(&res) < 0x1000)
		return NULL;
	return devm_ioremap(dev, res.start, resource_size(&res));
}

static int mfg_probe(struct platform_device *pdev)
{
	static const u32 stacks[] = { BIT(0), BIT(1) | BIT(5), BIT(2) | BIT(6),
		BIT(17) | BIT(21), BIT(18) | BIT(22) };
	struct device *dev = &pdev->dev;
	struct regulator *gpu, *sram;
	void __iomem *infra, *spm, *top, *cg, *base;
	u32 val, id, shaders;
	int ret, i;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	sram = devm_regulator_get_optional(dev, "_vsram_gpu");
	if (IS_ERR(sram))
		return dev_err_probe(dev, PTR_ERR(sram), "SRAM supply\n");
	gpu = devm_regulator_get_optional(dev, "_vgpu");
	if (IS_ERR(gpu))
		return dev_err_probe(dev, PTR_ERR(gpu), "GPU supply\n");
	if (regulator_is_enabled(sram) != 1 || regulator_is_enabled(gpu) != 1 ||
	    regulator_get_voltage(sram) != 750000 || regulator_get_voltage(gpu) != 750000)
		return -ERANGE;
	infra = map_node(dev, "/scpsys@10001000", 0);
	spm = map_node(dev, "/scpsys@10001000", 1);
	top = map_node(dev, "/scpsys@10001000", 2);
	cg = map_node(dev, "/g3d_config@13fbf000", 0);
	base = map_node(dev, "/mali@13000000", 0);
	if (!infra || !spm || !top || !cg || !base)
		return -ENOMEM;
	if ((readl(spm + 0x16c) | readl(spm + 0x170)) & GENMASK(8, 2))
		return -EBUSY;
	ret = regulator_enable(sram);
	if (ret)
		return ret;
	ret = regulator_enable(gpu);
	if (ret) {
		regulator_disable(sram);
		return ret;
	}
	/* CLK_CFG_5: select clk26m and clear MFG PDN before MFG0. */
	dev_info(dev, "cez-mfg: CLK_CFG_5=%#x\n", readl(top + 0x60));
	writel(BIT(15) | GENMASK(9, 8), top + 0x68);
	writel(BIT(21), top + 4);
	ret = readl_poll_timeout(top + 0x60, val, !(val & 0x8300), 5, 10000);
	if (ret)
		goto stopped;
	boot_khz = mfg_meter(top);
	dev_info(dev, "cez-mfg: reference %u kHz\n", boot_khz);
	if (boot_khz > 25000 && boot_khz < 27000) {
		/* Stock clk_sub_parent (82) = MAINPLL / 10, mux index 3. */
		writel(GENMASK(9, 8), top + 0x64);
		writel(BIT(21), top + 4);
		udelay(10);
		boot_khz = mfg_meter(top);
		if (boot_khz < 150000 || boot_khz > 300000 ||
		    (readl(top + 0x60) & 0x8300) != 0x300) {
			dev_warn(dev, "MFG parking clock %u kHz, reverting\n", boot_khz);
			writel(GENMASK(9, 8), top + 0x68);
			writel(BIT(21), top + 4);
			udelay(10);
			boot_khz = mfg_meter(top);
			if (readl(top + 0x60) & 0x8300)
				goto stopped;
		}
	}
	if (domain_on(spm, 0) || domain_on(spm, 1) || unprotect(infra))
		goto stopped;
	writel(BIT(0), cg + 8);
	if (readl_poll_timeout(cg, val, !(val & 1), 10, 10000))
		goto stopped;
	id = readl(base);
	shaders = readl(base + 0x100);
	dev_info(dev, "cez-mfg: GPU_ID=%#x shaders=%#x\n", id, shaders);
	if (!id || id == U32_MAX || !shaders || (shaders & ~0x660067))
		goto stopped;
	for (i = 0; i < ARRAY_SIZE(stacks); i++)
		if ((shaders & stacks[i]) && domain_on(spm, i + 2))
			goto stopped;
	ready = true;
	dev_info(dev, "cez-mfg: ready at %u kHz\n", boot_khz);
	return 0;
stopped:
	/* Do not drop supplies under a partially powered domain. */
	dev_err(dev, "cez-mfg: stopped, status=%#x/%#x; reboot required\n",
		readl(spm + 0x16c), readl(spm + 0x170));
	return 0;
}
static const struct of_device_id ids[] = {
	{ .compatible = "mediatek,gpufreq" }, {}
};
static struct platform_driver cez_driver = {
	.probe = mfg_probe,
	.driver = { .name = "cez-mfg", .of_match_table = ids, .suppress_bind_attrs = true },
};
static int __init cez_init(void)
{
	return platform_driver_register(&cez_driver);
}
module_init(cez_init);
MODULE_DESCRIPTION("Cezanne MT6885 GPU bring-up");
MODULE_LICENSE("GPL");
