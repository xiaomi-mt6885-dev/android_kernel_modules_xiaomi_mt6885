// SPDX-License-Identifier: GPL-2.0-only
/* J10 SCP platform preflight. No SCP bus access, even on success.
 * A separate power-test build briefly checks only the SSHUB supply.
 */
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/mfd/mt6359p/registers.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/of_platform.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/sizes.h>
#include <linux/regulator/consumer.h>

#include "mt6885-clk.h"
#include "j10-scp-checks.h"
#include "j10-scp-dt.h"
#include "j10-scp-share.h"

#ifdef J10_POWER_TEST
#include "j10-scp-power.h"
#define J10_NAME "j10-scp-power-test"
#else
#define J10_NAME "j10-scp-platform"
#endif

#include "j10-scp-inspect.h"

#ifdef J10_POWER_TEST
static int verify_supply(struct device *dev, struct regmap *map, struct j10_pmic_snapshot *raw)
{
	struct j10_supply supply = { .map = map };
	struct j10_pmic_snapshot test = {};
	int ret, restore;

	ret = j10_supply_dt(dev);
	if (!ret)
		ret = j10_supply_idle(map);
	if (ret)
		return ret;
	supply.rail = devm_regulator_get_exclusive(dev, "vcore-sshub");
	if (IS_ERR(supply.rail))
		return PTR_ERR(supply.rail);
	ret = j10_supply_on(&supply, &test);
	restore = j10_supply_off(&supply);
	if (restore)
		restore = j10_supply_off(&supply);
	if (!restore)
		devm_regulator_put(supply.rail);
	dev_info(dev, "SSHUB chip=%#x old_uv=%d mode=%#x en=%#x cfg=%#x\n",
		 supply.chip, supply.old_uv, supply.mode, supply.en, supply.cfg);
	dev_info(dev, "SSHUB verify=%d buck=%#x sram=%#x mode=%#x restore=%d\n",
		 ret, test.buck, test.sram, test.mode, restore);
	if (restore)
		dev_err(dev, "SSHUB restore failed: %d\n", restore);
	if (!ret && !restore)
		*raw = test;
	return restore ?: ret;
}
#endif

static int inspect_pmic(struct device *consumer, struct j10_snapshot *s)
{
	struct device_node *np __free(device_node) = of_find_node_by_path(J10_SCP_PMIC);
	struct platform_device *pdev;
	struct device *dev;
	struct regmap *map;
	int ret = -ENODEV;

	if (!np || !of_device_is_available(np) ||
	    !of_device_is_compatible(np, "mediatek,mt6359-pmic"))
		return ret;
	pdev = of_find_device_by_node(np);
	if (!pdev)
		return ret;
	dev = &pdev->dev;
	if (!device_trylock(dev)) {
		ret = -EBUSY;
		goto put;
	}
	if (!device_is_bound(dev) || !dev->parent ||
	    !of_device_is_compatible(dev->parent->of_node, "mediatek,mt6885-pwrap"))
		goto unlock;
	map = dev_get_regmap(dev->parent, NULL);
	if (!map)
		goto unlock;
	ret = j10_pmic_check(map, &s->supply);
#ifdef J10_POWER_TEST
	if (ret == -EHOSTDOWN && !s->share && !s->firmware && !s->mmio && !s->irqs &&
	    !s->ref && !s->top && !s->meter && !s->analog && !s->gpio)
		ret = verify_supply(consumer, map, &s->supply);
#endif
unlock:
	device_unlock(dev);
put:
	put_device(dev);
	return ret;
}

static ssize_t preflight_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	const struct j10_snapshot *s = dev_get_drvdata(dev);

	return sysfs_emit(buf,
#ifdef J10_POWER_TEST
			  "supply_test=1 started=0 share=%d firmware=%d mmio=%d irqs=%d\n"
#else
			  "probe_only=1 started=0 share=%d firmware=%d mmio=%d irqs=%d\n"
#endif
			  "ref_dt=%d top=%d cfg0=%#x meter_idle=%d ctrl=%#x apmixed_dt=%d\n"
			  "gpio=%d vreq=%u pmic=%d buck=%#x sram=%#x mode=%#x\n",
			  s->share, s->firmware, s->mmio, s->irqs, s->ref, s->top, s->selector,
			  s->meter, s->control, s->analog, s->gpio, s->vreq, s->pmic,
			  s->supply.buck, s->supply.sram, s->supply.mode);
}
static DEVICE_ATTR_RO(preflight);

static struct attribute *j10_attrs[] = {
	&dev_attr_preflight.attr,
	NULL
};
ATTRIBUTE_GROUPS(j10);

static int j10_scp_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct j10_snapshot *s;

	if (!j10_matches(dev->of_node))
		return -ENODEV;
	s = devm_kzalloc(dev, sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;
	inspect_board(pdev, s);
	s->pmic = inspect_pmic(dev, s);
	platform_set_drvdata(pdev, s);
	dev_info(dev, "probe only, no SCP start: share=%d fw=%d mmio=%d irqs=%d\n",
		 s->share, s->firmware, s->mmio, s->irqs);
	dev_info(dev, "ref_dt=%d top=%d cfg0=%#x meter_idle=%d ctrl=%#x apmixed_dt=%d\n",
		 s->ref, s->top, s->selector, s->meter, s->control, s->analog);
	dev_info(dev, "gpio=%d vreq=%u pmic=%d buck=%#x sram=%#x mode=%#x\n",
		 s->gpio, s->vreq, s->pmic, s->supply.buck, s->supply.sram, s->supply.mode);
	return 0;
}

static const struct of_device_id j10_scp_match[] = {
	{ .compatible = "mediatek,scp" },
	{}
};

static struct platform_driver j10_scp_driver = {
	.probe = j10_scp_probe,
	.driver = {
		.name = J10_NAME,
		.of_match_table = j10_scp_match,
		.dev_groups = j10_groups,
	},
};
module_platform_driver(j10_scp_driver);

MODULE_LICENSE("GPL");
#ifdef J10_POWER_TEST
MODULE_DESCRIPTION("Cezanne MT6885 SCP transient SSHUB regulator test");
#else
MODULE_DESCRIPTION("Cezanne MT6885 SCP read-only platform preflight");
#endif
