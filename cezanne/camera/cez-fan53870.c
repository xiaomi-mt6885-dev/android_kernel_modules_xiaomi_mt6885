// SPDX-License-Identifier: GPL-2.0-only
/*
 * FAN53870 camera regulators for Xiaomi Cezanne.
 * Adapted from the 4.14 FAN53870 driver by Zhongming Yang.
 * Copyright (c) 2019 ON Semiconductor
 * Copyright (C) 2021 XiaoMi, Inc.
 */
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>
#include <linux/regulator/of_regulator.h>

#include "fan53870-voltage.h"

#define FAN_PID		0x00
#define FAN_PRODUCT_ID	0x01
#define FAN_RID		0x01
#define FAN_ENABLE	0x03
#define FAN_VSET(id)	(0x04 + (id))

struct fan_rail {
	struct regulator_desc desc;
	struct regulator_init_data *init;
	int selector;
};

static const struct regmap_config fan_regmap = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = FAN_VSET(FAN_RAILS - 1),
};

static int fan_list_voltage(struct regulator_dev *rdev, unsigned int sel)
{
	int uv = fan_voltage(rdev_get_id(rdev), sel);

	/* VSET 0 is a readback default, never a programmable selector. */
	return !sel || uv < 0 ? 0 : uv;
}

static int fan_get_voltage(struct regulator_dev *rdev)
{
	int sel = regulator_get_voltage_sel_regmap(rdev);

	if (sel < 0)
		return sel;
	return fan_voltage(rdev_get_id(rdev), sel);
}

/* Keep an active camera supply unchanged. Verify the code before enabling. */
static int fan_program(struct regulator_dev *rdev, int sel)
{
	int old, ret;

	if (sel <= 0 || fan_voltage(rdev_get_id(rdev), sel) < 0)
		return -EINVAL;
	old = regulator_get_voltage_sel_regmap(rdev);
	if (old < 0)
		return old;
	if (old == sel)
		return 0;
	ret = regulator_is_enabled_regmap(rdev);
	if (ret < 0)
		return ret;
	if (ret)
		return -EBUSY;
	ret = regulator_set_voltage_sel_regmap(rdev, sel);
	if (ret)
		return ret;
	ret = regulator_get_voltage_sel_regmap(rdev);
	if (ret < 0)
		return ret;
	return ret == sel ? 0 : -EIO;
}

static int fan_set_voltage(struct regulator_dev *rdev, int min_uv, int max_uv,
			   unsigned int *selector)
{
	struct fan_rail *rail = rdev_get_drvdata(rdev);
	int sel, ret;

	/* A failed request must never fall back to a stale DT voltage. */
	rail->selector = -EINVAL;
	sel = fan_selector(rdev_get_id(rdev), min_uv, max_uv);
	if (sel < 0)
		return sel;
	ret = fan_program(rdev, sel);
	if (ret)
		return ret;
	*selector = sel;
	rail->selector = sel;
	return 0;
}

static int fan_enable(struct regulator_dev *rdev)
{
	struct fan_rail *rail = rdev_get_drvdata(rdev);
	int ret;

	ret = fan_program(rdev, rail->selector);
	if (ret)
		return ret;
	return regulator_enable_regmap(rdev);
}

static const struct regulator_ops fan_ops = {
	.list_voltage = fan_list_voltage,
	.get_voltage = fan_get_voltage,
	.set_voltage = fan_set_voltage,
	.is_enabled = regulator_is_enabled_regmap,
	.enable = fan_enable,
	.disable = regulator_disable_regmap,
};

static int fan_parse(struct device *dev, struct device_node *np,
		     struct fan_rail *rails)
{
	struct regulation_constraints *c;
	struct fan_rail *rail;
	struct regulator_desc *desc;
	const char *name;
	char expected[16];
	u32 init_uv;
	u16 id;

	if (of_property_count_u16_elems(np, "offset") != 1 ||
	    of_property_read_u16(np, "offset", &id) || id >= FAN_RAILS ||
	    of_property_read_string(np, "regulator-name", &name) ||
	    of_property_read_u32(np, "init-voltage", &init_uv))
		return -EINVAL;

	snprintf(expected, sizeof(expected), "fan53870-l%u", id + 1);
	rail = &rails[id];
	desc = &rail->desc;
	if (desc->name || strcmp(expected, name))
		return -EINVAL;

	desc->name = name;
	desc->owner = THIS_MODULE;
	desc->id = id;
	desc->type = REGULATOR_VOLTAGE;
	desc->ops = &fan_ops;
	desc->n_voltages = fan_max_sel(id) + 1;
	desc->vsel_reg = FAN_VSET(id);
	desc->vsel_mask = 0xff;
	desc->enable_reg = FAN_ENABLE;
	desc->enable_mask = BIT(id);

	rail->init = of_get_regulator_init_data(dev, np, desc);
	if (!rail->init)
		return -EINVAL;
	c = &rail->init->constraints;
	if (c->boot_on || c->always_on || c->uV_offset ||
	    c->min_uV != (id < 2 ? 528000 : 1500000) ||
	    c->max_uV > (id < 2 ? 1504000 : 3400000) ||
	    c->max_uV < c->min_uV || init_uv < c->min_uV || init_uv > c->max_uV)
		return -EINVAL;

	/* Never apply voltages at registration. Use init-voltage only on an
	 * explicit first enable if the consumer has not requested a voltage.
	 */
	c->apply_uV = false;
	/* Restrict J10's wider DT interval to documented VSET codes. */
	c->min_uV = fan_voltage(id, fan_min_sel(id));
	c->max_uV = min(c->max_uV, fan_voltage(id, fan_max_sel(id)));
	rail->selector = fan_selector(id, init_uv, c->max_uV);
	return rail->selector < 0 ? -EINVAL : 0;
}

/* RESET_B must rise with SDA and SCL idle (onsemi FAN53870/D, p. 20).
 * An explicit state keeps the driver core from driving GPIO134 before probe.
 * Let go of the adapter before any regmap operation takes its own I2C lock.
 */
static int fan_release_reset(struct i2c_client *client)
{
	struct pinctrl *pctl;
	struct pinctrl_state *active;
	int ret;

	pctl = devm_pinctrl_get(&client->dev);
	if (IS_ERR(pctl))
		return PTR_ERR(pctl);
	active = pinctrl_lookup_state(pctl, "active");
	if (IS_ERR(active))
		return PTR_ERR(active);

	i2c_lock_bus(client->adapter, I2C_LOCK_ROOT_ADAPTER);
	ret = pinctrl_select_state(pctl, active);
	if (!ret)
		usleep_range(100, 200);
	i2c_unlock_bus(client->adapter, I2C_LOCK_ROOT_ADAPTER);
	return ret;
}

static int fan_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct regulator_config cfg = { .dev = dev };
	const struct property *prop;
	struct fan_rail *rails;
	struct regmap *map;
	unsigned int pid, rid, mask, sel;
	int ret, i;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_device_is_compatible(dev->of_node, "onsemi,fan53870") ||
	    client->addr != 0x35 || client->adapter->nr != 7)
		return -ENODEV;

	/* The J10 has seven child rails, no software-controlled upstream
	 * supplies. Refuse a different topology instead of skipping parents.
	 */
	if (of_get_available_child_count(dev->of_node) != FAN_RAILS)
		return -EINVAL;
	for_each_property_of_node(dev->of_node, prop)
		if (strstr(prop->name, "-supply"))
			return -EINVAL;

	rails = devm_kcalloc(dev, FAN_RAILS, sizeof(*rails), GFP_KERNEL);
	if (!rails)
		return -ENOMEM;

	for_each_available_child_of_node_scoped(dev->of_node, np) {
		ret = fan_parse(dev, np, rails);
		if (ret)
			return dev_err_probe(dev, ret, "invalid regulator %pOF\n", np);
	}

	map = devm_regmap_init_i2c(client, &fan_regmap);
	if (IS_ERR(map))
		return PTR_ERR(map);
	cfg.regmap = map;
	ret = fan_release_reset(client);
	if (ret)
		return dev_err_probe(dev, ret, "GPIO134 RESET_B release failed\n");
	ret = regmap_read(map, FAN_PID, &pid);
	if (ret)
		return dev_err_probe(dev, ret, "PID read failed after GPIO134 high\n");
	if (pid != FAN_PRODUCT_ID)
		return dev_err_probe(dev, -ENODEV, "unexpected product ID 0x%02x\n", pid);
	ret = regmap_read(map, FAN_RID, &rid);
	if (!ret)
		ret = regmap_read(map, FAN_ENABLE, &mask);
	if (ret)
		return dev_err_probe(dev, ret, "RID or enable read failed\n");

	for (i = 0; i < FAN_RAILS; i++) {
		ret = regmap_read(map, FAN_VSET(i), &sel);
		if (ret)
			return ret;
		if ((mask & BIT(i)) && fan_voltage(i, sel) < 0)
			return dev_err_probe(dev, -ERANGE, "L%d active invalid VSET=%u\n",
					     i + 1, sel);
	}
	for_each_available_child_of_node_scoped(dev->of_node, np) {
		struct regulator_dev *rdev;
		u16 id;

		ret = of_property_read_u16(np, "offset", &id);
		if (ret || id >= FAN_RAILS)
			return -EINVAL;
		cfg.of_node = np;
		cfg.driver_data = &rails[id];
		cfg.init_data = rails[id].init;
		rdev = devm_regulator_register(dev, &rails[id].desc, &cfg);
		if (IS_ERR(rdev))
			return dev_err_probe(dev, PTR_ERR(rdev), "register L%d\n", id + 1);
	}
	dev_info(dev, "FAN53870 PID=%02x RID=%02x enable=%02x, seven rails registered\n",
		 pid, rid, mask);
	return 0;
}

static const struct of_device_id fan_of_match[] = {
	{ .compatible = "onsemi,fan53870" },
	{}
};
MODULE_DEVICE_TABLE(of, fan_of_match);

static struct i2c_driver fan_driver = {
	.driver = {
		.name = "cez-fan53870",
		.of_match_table = fan_of_match,
	},
	.probe = fan_probe,
};

/* Reject the old ambiguous layout before any driver's default pinctrl can
 * take effect. Check actual phandles and mux values, not just node names.
 */
static bool fan_pin_matches(struct device_node *dev, unsigned int index,
			    const char *path, u32 mux)
{
	struct device_node *state __free(device_node) =
		of_parse_phandle(dev, "pinctrl-0", index);
	struct device_node *known __free(device_node) = of_find_node_by_path(path);
	struct device_node *pins __free(device_node) = NULL;
	u32 value;

	if (!state || state != known || of_get_child_count(state) != 1)
		return false;

	pins = of_get_child_by_name(state, "pins_cmd_dat");
	return pins && of_property_count_u32_elems(pins, "pinmux") == 1 &&
		!of_property_read_u32(pins, "pinmux", &value) && value == mux &&
		of_property_present(pins, "output-high") &&
		!of_property_present(pins, "output-low");
}

static int __init fan_init(void)
{
	struct device_node *np __free(device_node) =
		of_find_node_by_path("/i2c7@11D03000/onsemi,ldo@35");
	struct device_node *touch __free(device_node) =
		of_find_node_by_path("/i2c0@11015000/gt9896@5d");
	struct device_node *other;
	u32 gpio[3];

	if (!of_machine_is_compatible("xiaomi,cezanne") || !np || !touch ||
	    !of_device_is_compatible(np, "onsemi,fan53870") ||
	    !of_device_is_available(np))
		return -ENODEV;

	for_each_compatible_node(other, NULL, "onsemi,fan53870") {
		if (np != other && of_device_is_available(other)) {
			of_node_put(other);
			return -EBUSY;
		}
	}

	if (of_property_count_strings(np, "pinctrl-names") != 1 ||
	    of_property_match_string(np, "pinctrl-names", "active") != 0 ||
	    of_property_count_u32_elems(np, "pinctrl-0") != 1 ||
	    of_property_present(np, "pinctrl-1") ||
	    !fan_pin_matches(np, 0, "/pinctrl/j10-fan53870-reset", 134 << 8) ||
	    of_property_count_u32_elems(touch, "pinctrl-0") != 2 ||
	    !fan_pin_matches(touch, 1, "/pinctrl/reset_active", 20 << 8) ||
	    of_property_read_u32_array(touch, "reset-gpios", gpio, 3) ||
	    gpio[1] != 20 || gpio[2]) {
		pr_err("cez-fan53870: refusing unverified FAN / Goodix reset pins\n");
		return -EBUSY;
	}

	return i2c_add_driver(&fan_driver);
}
module_init(fan_init);

static void __exit fan_exit(void)
{
	i2c_del_driver(&fan_driver);
}
module_exit(fan_exit);

MODULE_DESCRIPTION("Cezanne FAN53870 camera regulators");
MODULE_LICENSE("GPL v2");
