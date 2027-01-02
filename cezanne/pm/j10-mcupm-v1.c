// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 v1 MCUPM mailbox owner. Reserve resources and expose TASK_STA
 * on demand. TX and interrupt delivery must stay off until both types
 * of CPU_DVFS response have a verified consumer.
 */
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#include "j10-mcupm.h"
#include "j10-v1.h"

struct j10_mcupm {
	struct j10_v1_ops io;
	void __iomem *box[J10_NR_BOXES];
	void __iomem *control[J10_NR_RES - 1];
	struct regmap *top, *infra;
	struct mutex lock;
	bool suspended;
};

static struct regmap *j10_clock_map(const char *path, const char *compat, u32 start)
{
	struct device_node *np = of_find_node_by_path(path);
	struct regmap *map = ERR_PTR(-ENODEV);
	struct resource r;

	if (np && of_device_is_available(np) && of_device_is_compatible(np, compat) &&
	    of_device_is_compatible(np, "syscon") && !of_address_to_resource(np, 0, &r) &&
	    r.start == start && resource_size(&r) == 0x1000)
		map = syscon_node_to_regmap(np);
	of_node_put(np);
	return map;
}

static int j10_clocks(void *priv)
{
	struct j10_mcupm *mc = priv;
	u32 top, infra;
	int ret;

	ret = regmap_read(mc->top, 0x100, &top);
	if (ret)
		return ret;
	ret = regmap_read(mc->infra, 0x90, &infra);
	return ret ?: j10_v1_running(top, infra);
}

static u32 j10_slot(void *priv, unsigned int box, unsigned int byte)
{
	struct j10_mcupm *mc = priv;

	return readl(mc->box[box] + byte);
}

static ssize_t task_state_show(struct device *dev, struct device_attribute *attr,
			       char *buf)
{
	struct j10_mcupm *mc = dev_get_drvdata(dev);
	struct j10_mcupm_sample s;
	int ret;

	/* Unbind waits for sysfs users. Avoid blocking on the device lock
	 * while it is being removed or still probing.
	 */
	if (!device_trylock(dev))
		return -EBUSY;
	if (!device_is_bound(dev)) {
		device_unlock(dev);
		return -ENODEV;
	}
	mutex_lock(&mc->lock);
	ret = mc->suspended ? -EAGAIN : j10_v1_task(&mc->io, &s);
	mutex_unlock(&mc->lock);
	device_unlock(dev);
	if (ret)
		return ret;
	return sysfs_emit(buf, "task=%u task_ready=%u\n", s.task, s.task_ready);
}

static DEVICE_ATTR_ADMIN_RO(task_state);
static struct attribute *j10_attrs[] = {
	&dev_attr_task_state.attr,
	NULL,
};
ATTRIBUTE_GROUPS(j10);

static int j10_map(struct platform_device *pdev, struct j10_mcupm *mc)
{
	static const char * const suffix[] = { "base", "set", "clr", "send", "recv" };
	struct device *dev = &pdev->dev;
	struct resource *r, *map[J10_NR_BOXES][J10_NR_RES];
	struct device_node *np = dev->of_node;
	unsigned int i, j;
	u32 spec[J10_NR_BOXES * 3];
	char name[24];

	if (of_property_count_strings(np, "reg-names") != 1 + J10_NR_BOXES * J10_NR_RES ||
	    of_property_count_strings(np, "interrupt-names") != J10_NR_BOXES ||
	    of_property_count_u32_elems(np, "interrupts") != ARRAY_SIZE(spec) ||
	    of_property_read_u32_array(np, "interrupts", spec, ARRAY_SIZE(spec)))
		return -EINVAL;
	r = platform_get_resource_byname(pdev, IORESOURCE_MEM, "mcupm_base");
	if (!r || r->start != 0x10301000 || resource_size(r) != 0xb800 ||
	    (r->flags & (IORESOURCE_DISABLED | IORESOURCE_UNSET)))
		return -EINVAL;

	/* Reject the full layout before claiming anything. IRQs remain
	 * unrequested so pending firmware messages cannot be acknowledged.
	 */
	for (i = 0; i < J10_NR_BOXES; ++i) {
		snprintf(name, sizeof(name), "mbox%u", i);
		if (of_property_match_string(np, "interrupt-names", name) != i ||
		    spec[3 * i] || spec[3 * i + 1] != 178 + i || spec[3 * i + 2] != 4)
			return -EINVAL;
		for (j = 0; j < J10_NR_RES; ++j) {
			snprintf(name, sizeof(name), "mbox%u_%s", i, suffix[j]);
			r = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);
			if (!r || (r->flags & (IORESOURCE_DISABLED | IORESOURCE_UNSET)) ||
			    j10_v1_check(i, j, r->start, resource_size(r)))
				return -EINVAL;
			map[i][j] = r;
		}
	}

	for (i = 0; i < J10_NR_BOXES; ++i) {
		mc->box[i] = devm_ioremap_resource(dev, map[i][J10_BASE]);
		if (IS_ERR(mc->box[i]))
			return PTR_ERR(mc->box[i]);
	}
	for (j = 1; j < J10_NR_RES; ++j) {
		mc->control[j - 1] = devm_ioremap_resource(dev, map[0][j]);
		if (IS_ERR(mc->control[j - 1]))
			return PTR_ERR(mc->control[j - 1]);
	}
	return 0;
}

static int j10_mcupm_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np;
	struct j10_mcupm *mc;
	bool expected;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	np = of_find_node_by_path("/mcupm@10300000");
	expected = np && np == dev->of_node && of_device_is_available(np);
	of_node_put(np);
	if (!expected)
		return -ENODEV;

	mc = devm_kzalloc(dev, sizeof(*mc), GFP_KERNEL);
	if (!mc)
		return -ENOMEM;
	mc->top = j10_clock_map("/topckgen@10000000", "mediatek,topckgen", 0x10000000);
	if (IS_ERR(mc->top))
		return PTR_ERR(mc->top);
	mc->infra = j10_clock_map("/infracfg_ao@10001000", "mediatek,infracfg_ao", 0x10001000);
	if (IS_ERR(mc->infra))
		return PTR_ERR(mc->infra);
	ret = j10_map(pdev, mc);
	if (ret)
		return dev_err_probe(dev, ret, "invalid or busy v1 mailbox resources\n");
	mutex_init(&mc->lock);
	mc->io.priv = mc;
	mc->io.clock = j10_clocks;
	mc->io.read = j10_slot;
	platform_set_drvdata(pdev, mc);
	return 0;
}

static int j10_suspend(struct device *dev)
{
	struct j10_mcupm *mc = dev_get_drvdata(dev);

	mutex_lock(&mc->lock);
	mc->suspended = true;
	mutex_unlock(&mc->lock);
	return 0;
}

static int j10_resume(struct device *dev)
{
	struct j10_mcupm *mc = dev_get_drvdata(dev);

	mutex_lock(&mc->lock);
	mc->suspended = false;
	mutex_unlock(&mc->lock);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(j10_pm, j10_suspend, j10_resume);

static const struct of_device_id j10_mcupm_of[] = {
	{ .compatible = "mediatek,mcupm" },
	{}
};

static struct platform_driver j10_mcupm_driver = {
	.probe = j10_mcupm_probe,
	.driver = {
		.name = "j10-mcupm-v1",
		.of_match_table = j10_mcupm_of,
		.dev_groups = j10_groups,
		.pm = pm_sleep_ptr(&j10_pm),
	},
};
module_platform_driver(j10_mcupm_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MCUPM v1 read-only mailbox owner");
