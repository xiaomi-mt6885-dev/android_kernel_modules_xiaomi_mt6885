// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne MT6885 DVFSRC v3 passive status. No init, force, clock or QoS writes. */
#include <linux/arm-smccc.h>
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include "sample.h"

struct j10_dvfsrc {
	void __iomem *regs;
	struct regmap *top, *infra;
	bool suspended;
};

static int status_guard(void *ctx)
{
	struct j10_dvfsrc *d = ctx;
	struct arm_smccc_res res;
	u32 top, infra;
	int ret;

	/* 4.14 helio-dvfsrc-smc-control.h, only the firmware status query. */
	arm_smccc_smc(J10_SIP, J10_FW_STATUS, 0, 0, 0, 0, 0, 0, &res);
	if (res.a0 != 1)
		return -ENODEV;
	ret = regmap_read(d->top, J10_TOP, &top);
	if (!ret)
		ret = regmap_read(d->infra, J10_INFRA, &infra);
	return ret ?: j10_guard_values(res.a0, top, infra);
}

static u32 status_read(void *ctx, unsigned int offset)
{
	struct j10_dvfsrc *d = ctx;

	return readl(d->regs + offset);
}

static ssize_t status_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct j10_dvfsrc *d;
	struct j10_state st;
	int ret;

	/* The system sleep callbacks and unbind hold this same device mutex. */
	if (!device_trylock(dev))
		return -EBUSY;
	d = dev_get_drvdata(dev);
	if (!device_is_bound(dev) || !d)
		ret = -ENODEV;
	else if (d->suspended)
		ret = -EAGAIN;
	else {
		const struct j10_source io = { d, status_guard, status_read };

		ret = j10_sample(&io, &st);
	}
	device_unlock(dev);
	if (ret)
		return ret;
	return sysfs_emit(buf, "level=%#x opp=%u vcore_opp=%u ddr_opp=%u\n",
			  st.mask, st.opp, st.vcore, st.ddr);
}
static DEVICE_ATTR_ADMIN_RO(status);
static struct attribute *j10_attrs[] = { &dev_attr_status.attr, NULL };
ATTRIBUTE_GROUPS(j10);

static struct regmap *clock_status(const char *path, const char *compat, u32 start)
{
	struct device_node *np = of_find_node_by_path(path);
	struct regmap *map = ERR_PTR(-ENODEV);
	struct resource r;

	if (np && of_device_is_available(np) && of_device_is_compatible(np, compat) &&
	    of_device_is_compatible(np, "syscon") && !of_property_read_bool(np, "clocks") &&
	    !of_property_read_bool(np, "resets") && !of_address_to_resource(np, 0, &r) &&
	    r.start == start && resource_size(&r) == 0x1000)
		map = syscon_node_to_regmap(np);
	of_node_put(np);
	return map;
}

static int j10_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct device_node *expected;
	struct resource *r, *spm;
	struct j10_dvfsrc *d;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885") || !np ||
	    !of_device_is_available(np) ||
	    of_property_read_bool(np, "dvfsrc_flag") ||
	    of_property_count_u32_elems(np, "reg") != 8)
		return -ENODEV;
	expected = of_find_node_by_path("/dvfsrc@10012000");
	if (expected != np) {
		of_node_put(expected);
		return -ENODEV;
	}
	of_node_put(expected);
	r = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	spm = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	if (!r || !spm || r->start != 0x10012000 || spm->start != 0x10006000 ||
	    resource_size(r) != 0x1000 || resource_size(spm) != 0x1000 ||
	    (r->flags & (IORESOURCE_DISABLED | IORESOURCE_UNSET)))
		return -EINVAL;
	d = devm_kzalloc(dev, sizeof(*d), GFP_KERNEL);
	if (!d)
		return -ENOMEM;
	d->top = clock_status("/topckgen@10000000", "mediatek,topckgen", 0x10000000);
	if (IS_ERR(d->top))
		return PTR_ERR(d->top);
	d->infra = clock_status("/infracfg_ao@10001000", "mediatek,infracfg_ao", 0x10001000);
	if (IS_ERR(d->infra))
		return PTR_ERR(d->infra);
	/* The second resource overlaps SPM and stays entirely untouched. */
	d->regs = devm_ioremap_resource(dev, r);
	if (IS_ERR(d->regs))
		return PTR_ERR(d->regs);
	platform_set_drvdata(pdev, d);
	return 0;
}

static int j10_suspend(struct device *dev)
{
	struct j10_dvfsrc *d = dev_get_drvdata(dev);

	d->suspended = true;
	return 0;
}

static int j10_resume(struct device *dev)
{
	struct j10_dvfsrc *d = dev_get_drvdata(dev);

	d->suspended = false;
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(j10_pm, j10_suspend, j10_resume);
static const struct of_device_id j10_ids[] = {
	{ .compatible = "mediatek,dvfsrc" }, {}
};
MODULE_DEVICE_TABLE(of, j10_ids);
static struct platform_driver j10_driver = {
	.probe = j10_probe,
	.driver = {
		.name = "j10-dvfsrc",
		.of_match_table = j10_ids,
		.dev_groups = j10_groups,
		.pm = pm_sleep_ptr(&j10_pm),
	},
};
module_platform_driver(j10_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne read-only stable MT6885 DVFSRC status");
