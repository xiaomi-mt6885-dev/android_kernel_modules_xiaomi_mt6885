// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 SSPM v2 shared region and passive mailbox 3 consumer. */
#include <linux/io.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_address.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include "cfg.h"

struct j10_sspm {
	void __iomem *box;
	void __iomem *cfg;
	struct regmap *top, *infra;
	struct j10_reader io;
	u32 offset[J10_BLOCKS];
	struct mutex lock;
	bool suspended;
};

static int check_clock(void *data)
{
	struct j10_sspm *ss = data;
	u32 top, infra2, infra3;
	int ret;

	ret = regmap_read(ss->top, 0x90, &top);
	if (!ret)
		ret = regmap_read(ss->infra, 0xac, &infra2);
	if (!ret)
		ret = regmap_read(ss->infra, 0xc8, &infra3);
	return ret ?: j10_clocks_running(top, infra2, infra3);
}

static u32 read_slot(void *data, unsigned int word)
{
	struct j10_sspm *ss = data;

	return readl(ss->box + word * sizeof(u32));
}

static ssize_t snapshot_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct j10_sspm *ss = dev_get_drvdata(dev);
	struct j10_snapshot s;
	int ret;

	/* Never wait for detach while holding a sysfs reference. */
	if (!device_trylock(dev))
		return -EBUSY;
	mutex_lock(&ss->lock);
	if (!device_is_bound(dev))
		ret = -ENODEV;
	else if (ss->suspended)
		ret = -EAGAIN;
	else
		ret = j10_snapshot_read(&ss->io, &s);
	mutex_unlock(&ss->lock);
	device_unlock(dev);
	if (ret)
		return ret;
	return sysfs_emit(buf,
		"ap_ready=%u avail=%#x power=%#x action=%u off0=%u off1=%u isolate=%#x "
		"pause_ack=%u pending=%#x version=%u frozen=%u tick=%llu ts=%llu\n",
		s.ap_ready, s.avail, s.power, s.action, s.off[0], s.off[1], s.isolate,
		s.pause_ack, s.pending, (s.tick_h >> 28) & 7, s.tick_h >> 31,
		j10_counter(s.tick_h, s.tick_l), j10_counter(s.ts_h, s.ts_l));
}
static DEVICE_ATTR_ADMIN_RO(snapshot);

static ssize_t cfg_status_show(struct device *dev, struct device_attribute *attr,
				char *buf)
{
	struct j10_sspm *ss = dev_get_drvdata(dev);
	struct j10_cfg_status st;
	int ret;

	if (!device_trylock(dev))
		return -EBUSY;
	mutex_lock(&ss->lock);
	if (!device_is_bound(dev))
		ret = -ENODEV;
	else if (ss->suspended)
		ret = -EAGAIN;
	else {
		ret = check_clock(ss);
		if (!ret) {
			ret = j10_cfg_decode(readl(ss->cfg + J10_SSPM_CFG_SEMA), &st);
			if (!ret)
				ret = check_clock(ss);
		}
	}
	mutex_unlock(&ss->lock);
	device_unlock(dev);
	if (ret)
		return ret;
	return sysfs_emit(buf, "raw=%#x semaphore0=%u\n", st.raw, st.semaphore0);
}
static DEVICE_ATTR_ADMIN_RO(cfg_status);

static ssize_t regions_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	static const char * const names[] = {
		"platform", "pwrap", "pmic", "upd", "qos", "swpm", "met", "smi", "gpu"
	};
	struct j10_sspm *ss = dev_get_drvdata(dev);
	unsigned int i;
	int pos = 0;

	for (i = 0; i < ARRAY_SIZE(names); i++)
		pos += sysfs_emit_at(buf, pos, "%s offset=%#x size=%#x\n",
				     names[i], ss->offset[i], j10_block_size[i]);
	return pos;
}
static DEVICE_ATTR_ADMIN_RO(regions);
static struct attribute *j10_attrs[] = {
	&dev_attr_regions.attr, &dev_attr_snapshot.attr, &dev_attr_cfg_status.attr,
	NULL
};
ATTRIBUTE_GROUPS(j10);

static int split_pool(struct j10_sspm *ss)
{
	struct device_node *np;
	struct reserved_mem *pool;
	int ret = -EINVAL;

	np = of_find_node_by_path("/reserved-memory/reserve-memory-sspm_share");
	if (!np)
		return -ENODEV;
	if (of_device_is_available(np) &&
	    of_device_is_compatible(np, "mediatek,reserve-memory-sspm_share") &&
	    of_property_read_bool(np, "no-map") && !of_property_read_bool(np, "reusable")) {
		pool = of_reserved_mem_lookup(np);
		if (pool)
			ret = j10_split(pool->base, pool->size, ss->offset);
	}
	of_node_put(np);
	return ret;
}

static struct regmap *clock_map(const char *path, const char *compat, u32 start)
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

static int map_box(struct platform_device *pdev, struct j10_sspm *ss)
{
	static const char * const part[] = { "base", "set", "clr" };
	struct device_node *np = pdev->dev.of_node;
	struct resource *shared = NULL, *r;
	u32 spec[J10_IRQS * 3];
	unsigned int i;
	char name[24];

	if (of_property_count_strings(np, "reg-names") != J10_RANGES ||
	    of_property_count_u32_elems(np, "reg") != J10_RANGES * 4 ||
	    of_property_count_strings(np, "interrupt-names") != J10_IRQS ||
	    of_property_count_u32_elems(np, "interrupts") != ARRAY_SIZE(spec) ||
	    of_property_read_u32_array(np, "interrupts", spec, ARRAY_SIZE(spec)))
		return -EINVAL;
	for (i = 0; i < J10_IRQS; i++) {
		if (!i)
			strcpy(name, "ipc");
		else
			snprintf(name, sizeof(name), "mbox%u", i - 1);
		if (of_property_match_string(np, "interrupt-names", name) != i ||
		    j10_irq(i, &spec[3 * i]))
			return -EINVAL;
	}
	for (i = 0; i < J10_RANGES; i++) {
		if (i < 2)
			strcpy(name, i ? "cfgreg" : "sspm_base");
		else
			snprintf(name, sizeof(name), "mbox%u_%s", (i - 2) / 3, part[(i - 2) % 3]);
		r = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);
		if (of_property_match_string(np, "reg-names", name) != i ||
		    !r || (r->flags & (IORESOURCE_DISABLED | IORESOURCE_UNSET)) ||
		    j10_range(i, r->start, resource_size(r)))
			return -EINVAL;
		if (i == 2 + 3 * 3)
			shared = r;
	}
	ss->box = devm_ioremap_resource(&pdev->dev, shared);
	if (IS_ERR(ss->box))
		return PTR_ERR(ss->box);
	r = platform_get_resource_byname(pdev, IORESOURCE_MEM, "cfgreg");
	if (!r)
		return -EINVAL;
	ss->cfg = devm_ioremap_resource(&pdev->dev, r);
	return PTR_ERR_OR_ZERO(ss->cfg);
}

static int j10_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct j10_sspm *ss;
	struct device_node *node;
	bool match;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	node = of_find_node_by_path("/sspm@10400000");
	match = node && node == dev->of_node && of_device_is_available(node);
	of_node_put(node);
	if (!match)
		return -ENODEV;
	ss = devm_kzalloc(dev, sizeof(*ss), GFP_KERNEL);
	if (!ss)
		return -ENOMEM;
	ret = split_pool(ss);
	if (ret)
		return dev_err_probe(dev, ret, "invalid SSPM shared reservation\n");
	ss->top = clock_map("/topckgen@10000000", "mediatek,topckgen", 0x10000000);
	if (IS_ERR(ss->top))
		return PTR_ERR(ss->top);
	ss->infra = clock_map("/infracfg_ao@10001000", "mediatek,infracfg_ao", 0x10001000);
	if (IS_ERR(ss->infra))
		return PTR_ERR(ss->infra);
	ret = map_box(pdev, ss);
	if (ret)
		return dev_err_probe(dev, ret, "invalid or busy SSPM mailbox\n");
	ss->io = (struct j10_reader){ ss, check_clock, read_slot };
	mutex_init(&ss->lock);
	platform_set_drvdata(pdev, ss);
	return 0;
}

static int j10_suspend(struct device *dev)
{
	struct j10_sspm *ss = dev_get_drvdata(dev);

	mutex_lock(&ss->lock);
	ss->suspended = true;
	mutex_unlock(&ss->lock);
	return 0;
}

static int j10_resume(struct device *dev)
{
	struct j10_sspm *ss = dev_get_drvdata(dev);

	mutex_lock(&ss->lock);
	ss->suspended = false;
	mutex_unlock(&ss->lock);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(j10_pm, j10_suspend, j10_resume);
static const struct of_device_id j10_ids[] = {
	{ .compatible = "mediatek,sspm" }, {}
};

static struct platform_driver j10_driver = {
	.probe = j10_probe,
	.driver = {
		.name = "j10-sspm",
		.of_match_table = j10_ids,
		.dev_groups = j10_groups,
		.pm = pm_sleep_ptr(&j10_pm),
	},
};
module_platform_driver(j10_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne SSPM v2 shared memory layout and mailbox 3 status");
