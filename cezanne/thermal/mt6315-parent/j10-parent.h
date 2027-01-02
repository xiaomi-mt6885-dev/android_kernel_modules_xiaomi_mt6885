/* SPDX-License-Identifier: GPL-2.0-only */
/* Cezanne MT6315 IRQ provider for the private regulator build.
 * Based on stock/drivers/regulator/mt6315-regulator.c (C) 2019 MediaTek Inc.
 */
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/spmi.h>

#define J10_ENABLE	0x187
#define J10_SET		0x188
#define J10_CLEAR	0x189
#define J10_MASK	0x18a
#define J10_STATUS	0x18d
#define J10_TEMP	(BIT(4) | BIT(5))

static bool j10_thermal_irq;
module_param_named(thermal_irq, j10_thermal_irq, bool, 0400);
MODULE_PARM_DESC(thermal_irq, "Expose S6/S7 temperature IRQs on Cezanne bench builds");

struct j10_parent {
	struct mt6315_chip *chip;
	struct irq_domain *domain;
	struct mutex lock;
	int eint;
	unsigned int requested, active, touched;
	bool failed;
};

/* The upstream EINT is dedicated and exclusive. Only a single disable is
 * allowed on error. Never clear an unclassified or unowned interrupt.
 */
static void j10_irq_fault(struct j10_parent *p, int err)
{
	if (!p->failed) {
		p->failed = true;
		disable_irq_nosync(p->eint);
		dev_err(p->chip->dev, "MT6315 thermal IRQ stopped: %d\n", err);
	}
}

static void j10_bus_lock(struct irq_data *d)
{
	struct j10_parent *p = irq_data_get_irq_chip_data(d);

	mutex_lock(&p->lock);
}

static void j10_line_enable(struct irq_data *d)
{
	struct j10_parent *p = irq_data_get_irq_chip_data(d);

	p->requested |= BIT(irqd_to_hwirq(d));
}

static void j10_line_disable(struct irq_data *d)
{
	struct j10_parent *p = irq_data_get_irq_chip_data(d);

	p->requested &= ~BIT(irqd_to_hwirq(d));
}

static int j10_change(struct j10_parent *p)
{
	struct regmap *map = p->chip->regmap;
	unsigned int en, bits;
	int ret;

	if (p->requested == p->active)
		return 0;
	if (p->requested && p->requested != BIT(4) && p->requested != BIT(5))
		return -EINVAL;
	ret = regmap_read(map, J10_ENABLE, &en);
	if (ret || en != p->active)
		return ret ?: -EBUSY;
	bits = p->active & ~p->requested;
	if (bits) {
		ret = regmap_write(map, J10_CLEAR, bits);
		if (ret)
			return ret;
	}
	bits = p->requested & ~p->active;
	if (bits) {
		p->touched |= bits;
		ret = regmap_write(map, J10_SET, bits);
		if (ret)
			return ret;
	}
	ret = regmap_read(map, J10_ENABLE, &en);
	if (ret || en != p->requested)
		return ret ?: -EIO;
	p->active = p->requested;
	p->touched = p->active;
	return 0;
}

static void j10_bus_unlock(struct irq_data *d)
{
	struct j10_parent *p = irq_data_get_irq_chip_data(d);
	int ret;

	if (!p->failed) {
		ret = j10_change(p);
		if (ret)
			j10_irq_fault(p, ret);
	}
	mutex_unlock(&p->lock);
}

static int j10_set_type(struct irq_data *d, unsigned int type)
{
	return type == IRQ_TYPE_EDGE_RISING ? 0 : -EINVAL;
}

static struct irq_chip j10_irqchip = {
	.name = "mt6315-j10-temp",
	.irq_enable = j10_line_enable,
	.irq_disable = j10_line_disable,
	.irq_bus_lock = j10_bus_lock,
	.irq_bus_sync_unlock = j10_bus_unlock,
	.irq_set_type = j10_set_type,
};

static int j10_map(struct irq_domain *domain, unsigned int virq, irq_hw_number_t hw)
{
	int ret;

	if (hw != 4 && hw != 5)
		return -EINVAL;
	ret = irq_set_chip_data(virq, domain->host_data);
	if (ret)
		return ret;
	irq_set_chip_and_handler(virq, &j10_irqchip, handle_level_irq);
	irq_set_nested_thread(virq, true);
	irq_set_noprobe(virq);
	return 0;
}

static const struct irq_domain_ops j10_domain_ops = {
	.map = j10_map,
	.xlate = irq_domain_xlate_twocell,
};

static irqreturn_t j10_dispatch(int irq, void *data)
{
	struct j10_parent *p = data;
	struct regmap *map = p->chip->regmap;
	unsigned int status, virq;
	int ret;

	mutex_lock(&p->lock);
	if (p->failed)
		goto out;
	ret = regmap_read(map, J10_STATUS, &status);
	if (ret)
		goto fault;
	if (!status || status != p->active || (status != BIT(4) && status != BIT(5))) {
		ret = -EBUSY;
		goto fault;
	}
	virq = irq_find_mapping(p->domain, status == BIT(4) ? 4 : 5);
	if (!virq) {
		ret = -ENXIO;
		goto fault;
	}
	/* The nested handler changes masks using our slow-bus mutex. */
	mutex_unlock(&p->lock);
	handle_nested_irq(virq);
	mutex_lock(&p->lock);
	if (p->failed)
		goto out;
	ret = regmap_write(map, J10_STATUS, status);
	if (ret)
		goto fault;
	goto out;
fault:
	j10_irq_fault(p, ret);
out:
	mutex_unlock(&p->lock);
	return IRQ_HANDLED;
}

static void j10_remove_domain(void *arg)
{
	struct j10_parent *p = arg;
	unsigned int i, virq;

	/* Consumer device links must drain the child IRQs before supplier
	 * detach. free_irq() also waits for the parent thread to finish.
	 */
	free_irq(p->eint, p);
	if (p->touched && regmap_write(p->chip->regmap, J10_CLEAR, p->touched & J10_TEMP))
		dev_err(p->chip->dev, "MT6315 thermal IRQ clear failed on detach\n");
	if (p->domain) {
		for (i = 4; i <= 5; i++) {
			virq = irq_find_mapping(p->domain, i);
			if (virq)
				irq_dispose_mapping(virq);
		}
		irq_domain_remove(p->domain);
	}
}

/* Require the original parent, SID, EINT pin and trigger. No synthetic
 * platform device, extra SPMI map or shared parent IRQ.
 */
static int j10_eint(struct platform_device *pdev, struct mt6315_chip *chip)
{
	struct device *dev = &pdev->dev;
	struct device_node *node = dev->of_node;
	struct device_node *pmic = dev->parent->of_node;
	struct of_phandle_args a;
	struct spmi_device *sdev;
	struct irq_data *d;
	unsigned int pin = chip->slave_id == 6 ? 1 : 167;
	int irq;

	if (!node || !pmic || !of_device_is_compatible(pmic, "mediatek,mt6315") ||
	    strcmp(dev_driver_string(dev->parent), "mtk-spmi-pmic") ||
	    regmap_get_device(chip->regmap) != dev->parent ||
	    !of_property_read_bool(node, "interrupt-controller") ||
	    irq_find_host(node) || of_irq_count(node) != 1)
		return -ENODEV;
	sdev = spmi_find_device_by_of_node(pmic);
	if (!sdev)
		return -ENODEV;
	if (&sdev->dev != dev->parent || sdev->usid != chip->slave_id) {
		spmi_device_put(sdev);
		return -ENODEV;
	}
	spmi_device_put(sdev);
	if (of_irq_parse_one(node, 0, &a))
		return -EINVAL;
	irq = -EINVAL;
	if (!of_device_is_compatible(a.np, "mediatek,mt6885-pinctrl") ||
	    a.args_count != 4 || a.args[0] != pin || a.args[1] != IRQ_TYPE_LEVEL_HIGH ||
	    a.args[2] != pin || a.args[3] != 0)
		goto put;
	irq = platform_get_irq(pdev, 0);
	if (irq <= 0)
		goto put;
	d = irq_get_irq_data(irq);
	if (!d || !d->domain || irq_domain_get_of_node(d->domain) != a.np ||
	    irqd_to_hwirq(d) != pin || irqd_get_trigger_type(d) != IRQ_TYPE_LEVEL_HIGH)
		irq = -EINVAL;
put:
	of_node_put(a.np);
	return irq ?: -EINVAL;
}

static int j10_install(struct platform_device *pdev, struct mt6315_chip *chip)
{
	struct device *dev = &pdev->dev;
	struct j10_parent *p;
	unsigned int id, en, mask, pending;
	int ret, irq;

	irq = j10_eint(pdev, chip);
	if (irq < 0)
		return irq;
	ret = regmap_read(chip->regmap, MT6315_SWCID_H, &id);
	if (ret || id != 0x15)
		return ret ?: -ENODEV;
	ret = regmap_read(chip->regmap, J10_ENABLE, &en);
	if (!ret)
		ret = regmap_read(chip->regmap, J10_MASK, &mask);
	if (!ret)
		ret = regmap_read(chip->regmap, J10_STATUS, &pending);
	if (ret || en || pending || (mask & J10_TEMP))
		return ret ?: -EBUSY;
	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	p->chip = chip;
	p->eint = irq;
	mutex_init(&p->lock);
	ret = request_threaded_irq(irq, NULL, j10_dispatch, IRQF_ONESHOT | IRQF_NO_AUTOEN,
				   "mt6315-j10-temp", p);
	if (ret)
		return ret;
	p->domain = irq_domain_create_linear(dev_fwnode(dev), MT6315_REG_WIDTH,
					     &j10_domain_ops, p);
	if (!p->domain) {
		free_irq(irq, p);
		return -ENOMEM;
	}
	ret = devm_add_action_or_reset(dev, j10_remove_domain, p);
	if (!ret)
		enable_irq(irq);
	return ret;
}

static void j10_optional_irqs(struct platform_device *pdev, struct mt6315_chip *chip)
{
	int ret;

	if (!j10_thermal_irq || (chip->slave_id != 6 && chip->slave_id != 7) ||
	    !of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return;
	ret = j10_install(pdev, chip);
	if (ret)
		dev_err(&pdev->dev, "MT6315 thermal domain unavailable: %d\n", ret);
}
