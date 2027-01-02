// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne MT6885. Observe already-running LVTS controllers only. */
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/thermal.h>
#include <linux/unaligned.h>

#include "j10-lvts.h"

struct j10_lvts {
	struct j10_lvts_io io;
	struct regmap *infra;
	void __iomem *bank[ARRAY_SIZE(j10_lvts_count)];
	struct mutex lock;
	int golden;
	bool suspended;
};

struct j10_zone {
	struct j10_lvts *lvts;
	u32 mask;
};

static const struct {
	const char *name;
	u32 mask;
} groups[] = {
	{ "j10-lvts-cpu", 0x07 },
	{ "j10-lvts-apu", 0x08 },
	{ "j10-lvts-gpu", 0x10 },
	{ "j10-lvts-infracam", 0x20 },
	{ "j10-lvts-modem", 0x40 },
};

static int j10_check_clock(void *priv)
{
	struct j10_lvts *lvts = priv;
	u32 cg;
	int ret;

	/* INFRA_SW_CG_0, INFRACFG_AO_THERM_CG. Never ungate it here. */
	ret = regmap_read(lvts->infra, 0x90, &cg);
	return ret ?: ((cg & BIT(10)) ? -ENODATA : 0);
}

static u32 j10_read(void *priv, unsigned int tc, unsigned int off)
{
	struct j10_lvts *lvts = priv;

	return readl(lvts->bank[tc] + off);
}

static int j10_sample(struct j10_zone *zone, int *temp)
{
	struct j10_lvts *lvts = zone->lvts;
	int ret;

	mutex_lock(&lvts->lock);
	ret = lvts->suspended ? -EAGAIN :
		j10_lvts_hottest(&lvts->io, zone->mask, lvts->golden, temp);
	mutex_unlock(&lvts->lock);
	return ret;
}

static int j10_get_temp(struct thermal_zone_device *tz, int *temp)
{
	return j10_sample(thermal_zone_device_priv(tz), temp);
}

static const struct thermal_zone_device_ops j10_ops = {
	.get_temp = j10_get_temp,
};

static void j10_unregister(void *data)
{
	thermal_zone_device_unregister(data);
}

static int j10_infra(struct j10_lvts *lvts, struct device_node *np)
{
	struct of_phandle_args clk;
	struct resource r;
	int ret;

	ret = of_parse_phandle_with_args(np, "clocks", "#clock-cells", 0, &clk);
	if (ret)
		return ret;
	ret = -EINVAL;
	if (clk.args_count == 1 && clk.args[0] == 12 &&
	    of_device_is_available(clk.np) &&
	    of_device_is_compatible(clk.np, "mediatek,infracfg_ao") &&
	    !of_address_to_resource(clk.np, 0, &r) && r.start == 0x10001000 &&
	    resource_size(&r) == 0x1000) {
		lvts->infra = syscon_node_to_regmap(clk.np);
		ret = PTR_ERR_OR_ZERO(lvts->infra);
	}
	of_node_put(clk.np);
	return ret;
}

static int j10_lvts_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *chosen;
	struct j10_lvts *lvts;
	struct resource *r;
	const u8 *tag;
	int len = 0, ret, temp, active = 0;
	unsigned int i;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	r = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!r || r->start != 0x1100b000 || resource_size(r) != 0x26e200 ||
	    (r->flags & (IORESOURCE_DISABLED | IORESOURCE_UNSET)))
		return -EINVAL;

	lvts = devm_kzalloc(dev, sizeof(*lvts), GFP_KERNEL);
	if (!lvts)
		return -ENOMEM;
	chosen = of_find_node_by_path("/chosen");
	if (!chosen)
		return -ENODEV;
	tag = of_get_property(chosen, "atag,devinfo", &len);
	lvts->golden = j10_lvts_golden(tag, len);
	of_node_put(chosen);
	if (lvts->golden < 0)
		return dev_err_probe(dev, lvts->golden, "missing J10 LVTS calibration\n");
	ret = j10_infra(lvts, dev->of_node);
	if (ret)
		return ret;
	ret = j10_check_clock(lvts);
	if (ret)
		return dev_err_probe(dev, ret, "LVTS bus clock unavailable\n");

	/* Do not claim the entire DT range. Leave other peripherals alone. */
	for (i = 0; i < ARRAY_SIZE(lvts->bank); ++i) {
		struct resource tc = DEFINE_RES_MEM(r->start + j10_lvts_offset(i),
						    J10_LVTS_STRIDE);

		lvts->bank[i] = devm_ioremap_resource(dev, &tc);
		if (IS_ERR(lvts->bank[i]))
			return PTR_ERR(lvts->bank[i]);
	}
	mutex_init(&lvts->lock);
	lvts->io.priv = lvts;
	lvts->io.check_clock = j10_check_clock;
	lvts->io.read = j10_read;
	platform_set_drvdata(pdev, lvts);
	for (i = 0; i < ARRAY_SIZE(groups); ++i) {
		struct thermal_zone_device *tz;
		struct j10_zone *zone = devm_kzalloc(dev, sizeof(*zone), GFP_KERNEL);

		if (!zone)
			return -ENOMEM;
		zone->lvts = lvts;
		zone->mask = groups[i].mask;
		ret = j10_sample(zone, &temp);
		if (ret) {
			dev_info(dev, "%s unavailable (%d)\n", groups[i].name, ret);
			continue;
		}
		tz = thermal_zone_device_register_with_trips(groups[i].name,
						NULL, 0, zone, &j10_ops, NULL, 0, 0);
		if (IS_ERR(tz))
			return PTR_ERR(tz);
		ret = devm_add_action_or_reset(dev, j10_unregister, tz);
		if (ret)
			return ret;
		ret = thermal_zone_device_enable(tz);
		if (ret)
			return ret;
		dev_info(dev, "%s %d mC\n", groups[i].name, temp);
		active++;
	}
	return active ? 0 : -ENODATA;
}

static int j10_sleep(struct device *dev)
{
	struct j10_lvts *lvts = dev_get_drvdata(dev);

	mutex_lock(&lvts->lock);
	lvts->suspended = true;
	mutex_unlock(&lvts->lock);
	return 0;
}

static int j10_wake(struct device *dev)
{
	struct j10_lvts *lvts = dev_get_drvdata(dev);

	mutex_lock(&lvts->lock);
	lvts->suspended = false;
	mutex_unlock(&lvts->lock);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(j10_pm, j10_sleep, j10_wake);

static const struct of_device_id j10_lvts_of[] = {
	{ .compatible = "mediatek,therm_ctrl" },
	{}
};

/* Manual load only until firmware handoff is confirmed on this board. */
static struct platform_driver j10_lvts_driver = {
	.probe = j10_lvts_probe,
	.driver = {
		.name = "j10-lvts",
		.of_match_table = j10_lvts_of,
		.pm = pm_sleep_ptr(&j10_pm),
	},
};
module_platform_driver(j10_lvts_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 read-only LVTS thermal zones");
