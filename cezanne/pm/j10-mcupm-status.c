// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 MCUPM v1 diagnostic. No platform binding or bus access on load. */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/string.h>

#include "j10-mcupm.h"

/* Stock mt6885/mtk_lp_plat_apmcu_mbox.h. Slots are 32-bit words. */
#define MBOX_MCDI		3
#define TASK_STA		8

static bool j10_resource(struct platform_device *pdev, const char *name,
			 resource_size_t base, resource_size_t size)
{
	struct resource *r = platform_get_resource_byname(pdev, IORESOURCE_MEM,
							   name);

	return r && !(r->flags & (IORESOURCE_DISABLED | IORESOURCE_UNSET)) &&
	       r->start == base && resource_size(r) == size;
}

static bool j10_owner(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct device_node *expected;
	bool matches;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885") ||
	    !device_is_bound(dev) || strcmp(dev_driver_string(dev), "mcupm") ||
	    !np || !of_device_is_available(np) ||
	    !of_device_is_compatible(np, "mediatek,mcupm"))
		return false;

	expected = of_find_node_by_path("/mcupm@10300000");
	matches = np == expected;
	of_node_put(expected);

	return matches && j10_resource(pdev, "mcupm_base", 0x10301000, 0xb800) &&
	       j10_resource(pdev, "mbox3_base", 0x1031fec0, 0xa0);
}

int j10_mcupm_v1_snapshot(struct platform_device *owner,
			  int (*read_slot)(unsigned int, unsigned int,
					   void *, unsigned int),
			  struct j10_mcupm_sample *sample)
{
	u32 task = ~0U;
	int ret;

	if (!sample)
		return -EINVAL;
	sample->task = ~0U;
	sample->task_ready = false;
	if (!owner || !read_slot)
		return -EINVAL;
	if (!device_trylock(&owner->dev))
		return -EBUSY;

	if (!j10_owner(owner)) {
		ret = -ENODEV;
		goto out;
	}

	ret = read_slot(MBOX_MCDI, TASK_STA, &task, 1);
	if (ret) {
		if (ret > 0)
			ret = -EIO;
		goto out;
	}
	ret = j10_decode_task(task, sample);
out:
	device_unlock(&owner->dev);
	return ret;
}
EXPORT_SYMBOL_GPL(j10_mcupm_v1_snapshot);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MCUPM v1 owner-side TASK_STA diagnostic");
