// SPDX-License-Identifier: GPL-2.0-only
/* One-shot resource check. No SPI transfer, reset toggle, IRQ or power enable. */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/pinctrl/consumer.h>
#include <linux/regulator/consumer.h>
#include <linux/spi/spi.h>

static int j10_fp_check(struct spi_device *spi)
{
	static const char * const states[] = { "default", "reset_high", "reset_low", "eint_init" };
	struct device *dev = &spi->dev;
	struct device_node *np;
	struct platform_device *fp;
	struct pinctrl *pins;
	struct regulator *vfp;
	int i, irq, value, ret = 0;

	if (!of_machine_is_compatible("xiaomi,cezanne") || spi->controller->bus_num != 1 ||
	    !of_device_is_compatible(dev->of_node->parent, "xiaomi,cezanne-spi1") ||
	    !of_property_present(dev->of_node, "vfp-supply"))
		return -ENODEV;
	np = of_find_node_by_path("/fingerprint");
	if (!np)
		return -ENODEV;
	fp = of_find_device_by_node(np);
	of_node_put(np);
	if (!fp)
		return -EPROBE_DEFER;
	irq = platform_get_irq(fp, 0);
	if (irq < 0) {
		ret = irq;
		goto out;
	}
	pins = pinctrl_get(&fp->dev);
	if (IS_ERR(pins)) {
		ret = PTR_ERR(pins);
		goto out;
	}
	for (i = 0; i < ARRAY_SIZE(states); i++) {
		struct pinctrl_state *state = pinctrl_lookup_state(pins, states[i]);

		if (IS_ERR(state)) {
			ret = PTR_ERR(state);
			break;
		}
	}
	pinctrl_put(pins);
	if (ret)
		goto out;
	vfp = regulator_get_optional(dev, "vfp");
	if (IS_ERR(vfp)) {
		ret = PTR_ERR(vfp);
		goto out;
	}
	/* Stock J10 CONFIG_GODDIX_G6_SENSOR requests 3.0 V. */
	value = regulator_is_supported_voltage(vfp, 3000000, 3000000);
	if (value <= 0) {
		ret = value ?: -ERANGE;
	} else {
		value = regulator_is_enabled(vfp);
		if (value < 0)
			ret = value;
		else
			dev_info(dev, "J10 resources OK, IRQ %d, VFP 3V supported, enabled=%d\n",
				 irq, value);
	}
	regulator_put(vfp);
out:
	put_device(&fp->dev);
	if (ret)
		return dev_err_probe(dev, ret, "Goodix resource check failed\n");
	return 0;
}

static const struct of_device_id j10_fp_of[] = {
	{ .compatible = "goodix,goodix-fp" }, {}
};
static const struct spi_device_id j10_fp_ids[] = {
	{ "goodix-fp" }, {}
};
static struct spi_driver j10_fp_driver = {
	.driver = { .name = "j10-fp-check", .of_match_table = j10_fp_of },
	.id_table = j10_fp_ids,
	.probe = j10_fp_check,
};
module_spi_driver(j10_fp_driver);
MODULE_DESCRIPTION("J10 fingerprint socket resource check");
MODULE_LICENSE("GPL");
