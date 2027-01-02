// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne MT6885T CPU rail monitor. Reuse the two existing PMIC buses.
 * The mailbox command path stays disconnected until the transport exists.
 */
#include <linux/hwmon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/spmi.h>

#include "j10-dvfs.h"
#include "j10-railmon.h"

#define J10_BUCK "/spmi@10027000/mt6315@6"
#define J10_REGS J10_BUCK "/mt6315_6_regulator/"
#define J10_WRAP "/pwrap@10026000"
#define J10_LDO J10_WRAP "/mt6359-pmic/mt6359regulator/"

struct j10_dvfsp {
	struct mutex lock;
	bool suspended;
};

static bool j10_supply(struct device_node *np, const char *path,
		       const char *name, const char *prop)
{
	struct device_node *r = of_find_node_by_path(path);
	struct device_node *link = prop ? of_parse_phandle(np, prop, 0) : NULL;
	const char *label;
	bool ok = r && of_device_is_available(r) && (!prop || link == r) &&
		!of_property_read_string(r, "regulator-name", &label) && !strcmp(name, label);

	of_node_put(link);
	of_node_put(r);
	return ok;
}

static struct device *j10_provider(bool sram)
{
	struct device_node *np = of_find_node_by_path(sram ? J10_WRAP : J10_BUCK);
	struct device *dev = NULL;

	if (!np || !of_device_is_available(np))
		goto out;
	if (sram && of_device_is_compatible(np, "mediatek,mt6885-pwrap")) {
		struct platform_device *pdev = of_find_device_by_node(np);

		if (pdev)
			dev = &pdev->dev;
	} else if (!sram && of_device_is_compatible(np, "mediatek,mt6315")) {
		struct spmi_device *sdev = spmi_find_device_by_of_node(np);

		if (sdev && sdev->usid == 6)
			dev = &sdev->dev;
		else if (sdev)
			spmi_device_put(sdev);
	}
out:
	of_node_put(np);
	return dev;
}

static int j10_pmic_read(void *priv, u32 reg, u32 *val)
{
	return regmap_read(priv, reg, val);
}

/* Keep the regmap owner's lock while using its devres. Never cache a
 * borrowed map, take two provider locks, or create a second regmap.
 */
static int j10_channel(unsigned int n, struct j10_rail *out)
{
	struct j10_reader io = { .read = j10_pmic_read };
	bool sram = j10_inputs[n].sram;
	struct device *dev = j10_provider(sram);
	int ret = -EBUSY;

	if (!dev)
		return -ENODEV;
	if (!device_trylock(dev))
		goto put;
	ret = -ENODEV;
	if (!device_is_bound(dev) ||
	    strcmp(dev_driver_string(dev), sram ? "mt-pmic-pwrap" : "mtk-spmi-pmic"))
		goto unlock;
	io.priv = dev_get_regmap(dev, NULL);
	if (io.priv && regmap_get_device(io.priv) == dev)
		ret = j10_rail_sample(&io, n, out);
unlock:
	device_unlock(dev);
put:
	put_device(dev);
	return ret;
}

static int j10_read(struct device *dev, enum hwmon_sensor_types type, u32 attr,
		    int channel, long *val)
{
	struct j10_dvfsp *pm = dev_get_drvdata(dev);
	struct j10_rail r;
	int ret;

	if (type != hwmon_in || attr != hwmon_in_input || (unsigned int)channel >= ARRAY_SIZE(j10_inputs))
		return -EOPNOTSUPP;
	mutex_lock(&pm->lock);
	ret = pm->suspended ? -EAGAIN : j10_channel(channel, &r);
	mutex_unlock(&pm->lock);
	if (!ret)
		*val = DIV_ROUND_CLOSEST(r.uv, 1000);
	return ret;
}

static int j10_label(struct device *dev, enum hwmon_sensor_types type, u32 attr,
		     int channel, const char **str)
{
	if (type != hwmon_in || attr != hwmon_in_label || (unsigned int)channel >= ARRAY_SIZE(j10_inputs))
		return -EOPNOTSUPP;
	*str = j10_inputs[channel].name;
	return 0;
}

static const struct hwmon_ops j10_ops = {
	.visible = 0400,
	.read = j10_read,
	.read_string = j10_label,
};
#define J10_CHANNEL (HWMON_I_INPUT | HWMON_I_LABEL)
static const struct hwmon_channel_info * const j10_info[] = {
	HWMON_CHANNEL_INFO(in, J10_CHANNEL, J10_CHANNEL, J10_CHANNEL, J10_CHANNEL),
	NULL
};
static const struct hwmon_chip_info j10_chip = {
	.ops = &j10_ops,
	.info = j10_info,
};

static int j10_bank(struct j10_rails *r)
{
	struct j10_rail *inputs[] = { &r->proc1, &r->sram1, &r->proc2, &r->sram2 };
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(inputs); ++i) {
		ret = j10_channel(i, inputs[i]);
		if (ret)
			return ret;
	}
	return 0;
}

static ssize_t rails_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct j10_dvfsp *pm = dev_get_drvdata(dev);
	struct j10_rails a, b;
	struct j10_v1_plan plan;
	int ret;

	mutex_lock(&pm->lock);
	ret = pm->suspended ? -EAGAIN : j10_bank(&a);
	if (!ret)
		ret = j10_bank(&b);
	if (!ret)
		ret = j10_dvfs_v1_plan(&a, &b, &plan);
	mutex_unlock(&pm->lock);
	if (ret)
		return ret;

	return sysfs_emit(buf,
		"proc1_uv=%d sram1_uv=%d proc2_uv=%d sram2_uv=%d\n"
		"10uv LL=%u/%u L=%u/%u CCI=%u/%u\n",
		a.proc1.uv, a.sram1.uv, a.proc2.uv, a.sram2.uv,
		plan.voltage[0][2], plan.voltage[0][3],
		plan.voltage[1][2], plan.voltage[1][3],
		plan.voltage[2][2], plan.voltage[2][3]);
}
static DEVICE_ATTR_ADMIN_RO(rails);
static struct attribute *j10_attrs[] = { &dev_attr_rails.attr, NULL };
ATTRIBUTE_GROUPS(j10);

static int j10_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = of_find_node_by_path("/dvfsp@0011bc00");
	struct j10_dvfs_tables tables;
	struct j10_dvfsp *pm;
	struct device *hw;
	int ret;

	ret = np && np == dev->of_node ? j10_dvfs_prepare(&tables) : -ENODEV;
	of_node_put(np);
	if (ret)
		return ret;
	np = dev->of_node;
	if (!j10_supply(np, J10_REGS "6_vbuck1", "6_vbuck1", "proc1-supply") ||
	    !j10_supply(np, J10_REGS "6_vbuck3", "6_vbuck3", "proc2-supply") ||
	    !j10_supply(np, J10_LDO "ldo_vsram_proc1", "vsram_proc1", NULL) ||
	    !j10_supply(np, J10_LDO "ldo_vsram_proc2", "vsram_proc2", NULL))
		return -EINVAL;

	pm = devm_kzalloc(dev, sizeof(*pm), GFP_KERNEL);
	if (!pm)
		return -ENOMEM;
	mutex_init(&pm->lock);
	platform_set_drvdata(pdev, pm);
	hw = devm_hwmon_device_register_with_info(dev, "j10dvfsp", pm, &j10_chip, NULL);
	return PTR_ERR_OR_ZERO(hw);
}

/* Gate the monitor before either bus starts system suspend. */
static int j10_prepare(struct device *dev)
{
	struct j10_dvfsp *pm = dev_get_drvdata(dev);

	mutex_lock(&pm->lock);
	pm->suspended = true;
	mutex_unlock(&pm->lock);
	return 0;
}

static void j10_complete(struct device *dev)
{
	struct j10_dvfsp *pm = dev_get_drvdata(dev);

	mutex_lock(&pm->lock);
	pm->suspended = false;
	mutex_unlock(&pm->lock);
}

static const struct dev_pm_ops j10_pm = {
	.prepare = j10_prepare,
	.complete = j10_complete,
};
static const struct of_device_id j10_match[] = {
	{ .compatible = "mediatek,mt6885-dvfsp" },
	{}
};
static struct platform_driver j10_driver = {
	.probe = j10_probe,
	.driver = {
		.name = "j10-dvfsp",
		.of_match_table = j10_match,
		.dev_groups = j10_groups,
		.pm = pm_sleep_ptr(&j10_pm),
	},
};
module_platform_driver(j10_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne CPU and SRAM DA voltage monitoring for MT6885T DVFS");
