// SPDX-License-Identifier: GPL-2.0-only
/* Xiaomi J10 physical tray switch, see 4.14 drivers/misc/simtray.c. */
#include <linux/device.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/driver.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#include "tray.h"

static ssize_t status_show(struct device *dev, struct device_attribute *attr,
			   char *buf)
{
	int value = tray_sample(dev_get_drvdata(dev));

	return value < 0 ? value : sysfs_emit(buf, "%d\n", value);
}
static DEVICE_ATTR_RO(status);

static struct attribute *tray_attrs[] = {
	&dev_attr_status.attr,
	NULL,
};
ATTRIBUTE_GROUPS(tray);

static int match_gpio_parent(struct gpio_chip *chip, const void *node)
{
	return chip->parent && chip->parent->of_node == node;
}

static void release_gpio_device(void *data)
{
	/* gpio_device_put() is absent from the Android 17 KMI. This is its
	 * equivalent using the exported backing-device accessor.
	 */
	put_device(gpio_device_to_device(data));
}

static int tray_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct device_node *pio, *tray;
	struct gpio_device *gdev;
	struct gpio_desc *desc;
	u32 cells[3];
	int ret;

	if (!np || !of_device_is_compatible(of_root, "xiaomi,cezanne") ||
	    !of_device_is_compatible(of_root, "mediatek,mt6885"))
		return -ENODEV;
	tray = of_find_node_by_path("/odm/simtray");
	ret = np == tray;
	of_node_put(tray);
	if (!ret)
		return -ENODEV;
	if (of_property_count_u32_elems(np, "status-gpio") != ARRAY_SIZE(cells) ||
	    of_property_read_u32_array(np, "status-gpio", cells, ARRAY_SIZE(cells)) ||
	    !tray_wiring(cells))
		return -EINVAL;

	pio = of_find_node_by_path("/pinctrl");
	if (!pio || !of_device_is_available(pio) ||
	    !of_device_is_compatible(pio, "mediatek,mt6885-pinctrl") ||
	    pio->phandle != cells[0]) {
		of_node_put(pio);
		return -EINVAL;
	}

	/* The switch is also INT_SIM1_MODE1. Requesting the GPIO could mux
	 * it away from that input. Hold only the controller object alive.
	 */
	gdev = gpio_device_find(pio, match_gpio_parent);
	of_node_put(pio);
	if (!gdev)
		return -EPROBE_DEFER;
	ret = devm_add_action_or_reset(dev, release_gpio_device, gdev);
	if (ret)
		return ret;
	desc = gpio_device_get_desc(gdev, cells[1]);
	if (IS_ERR(desc))
		return PTR_ERR(desc);
	ret = tray_sample(desc);
	if (ret < 0)
		return ret;
	platform_set_drvdata(pdev, desc);
	return 0;
}

static const struct of_device_id tray_match[] = {
	{ .compatible = "xiaomi,simtray-status" },
	{}
};
MODULE_DEVICE_TABLE(of, tray_match);

static struct platform_driver tray_driver = {
	.probe = tray_probe,
	.driver = {
		.name = "simtray-status",
		.of_match_table = tray_match,
		.dev_groups = tray_groups,
	},
};
module_platform_driver(tray_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne read-only physical SIM tray switch");
