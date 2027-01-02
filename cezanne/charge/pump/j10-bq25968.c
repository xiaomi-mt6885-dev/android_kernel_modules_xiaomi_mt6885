// SPDX-License-Identifier: GPL-2.0-only
/* Manual observer for the existing J10 standalone charge pump. */
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/power_supply.h>
#include <linux/swab.h>

#include "pump.h"

#define J10_SUPPLY "bq2597x-standalone"
#define J10_NODE "/i2c9@11CB1000/bq2597x-standalone@66"

struct j10_pump {
	struct i2c_client *client;
	struct mutex lock;
	bool suspended;
};

static int j10_measure(struct j10_pump *p, unsigned int ch, int *out)
{
	int ret;

	mutex_lock(&p->lock);
	ret = p->suspended ? -ENODATA : j10_adc(p->client, ch, out);
	mutex_unlock(&p->lock);
	return ret;
}

static int j10_sample(struct j10_pump *p, struct pump_status *s)
{
	int ret;

	mutex_lock(&p->lock);
	ret = p->suspended ? -ENODATA : j10_live(p->client, s);
	mutex_unlock(&p->lock);
	return ret;
}

static int j10_get(struct power_supply *psy, enum power_supply_property prop,
		   union power_supply_propval *val)
{
	struct j10_pump *p = power_supply_get_drvdata(psy);
	struct pump_status s;
	int ret;

	switch (prop) {
	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = "BQ25968";
		return 0;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		return j10_measure(p, J10_VBUS, &val->intval);
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		return j10_measure(p, J10_IBUS, &val->intval);
	case POWER_SUPPLY_PROP_HEALTH:
	case POWER_SUPPLY_PROP_PRESENT:
		ret = j10_sample(p, &s);
		if (ret)
			return ret;
		if (prop == POWER_SUPPLY_PROP_PRESENT)
			val->intval = !!(s.alarms & BQ2597X_ADAPTER_INSERT_STAT_MASK);
		else
			val->intval = j10_health(s.faults);
		return 0;
	default:
		return -EINVAL;
	}
}

static const enum power_supply_property j10_props[] = {
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
};

static const struct power_supply_desc j10_desc = {
	.name = J10_SUPPLY,
	/* The main charger owns system power and online state. */
	.type = POWER_SUPPLY_TYPE_UNKNOWN,
	.get_property = j10_get,
	.properties = j10_props,
	.num_properties = ARRAY_SIZE(j10_props),
	.no_thermal = true,
};

static ssize_t live_status_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct j10_pump *p = power_supply_get_drvdata(dev_get_drvdata(dev));
	struct pump_status s;
	int ret = j10_sample(p, &s);

	return ret ?: pump_format(buf, &s);
}
static DEVICE_ATTR_ADMIN_RO(live_status);

static ssize_t j10_show(struct device *dev, unsigned int ch, char *buf)
{
	struct j10_pump *p = power_supply_get_drvdata(dev_get_drvdata(dev));
	int val, ret = j10_measure(p, ch, &val);

	return ret ?: sysfs_emit(buf, "%d\n", val);
}
static ssize_t battery_voltage_uv_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return j10_show(dev, J10_VBAT, buf);
}
static DEVICE_ATTR_ADMIN_RO(battery_voltage_uv);
static ssize_t battery_current_ua_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return j10_show(dev, J10_IBAT, buf);
}
static DEVICE_ATTR_ADMIN_RO(battery_current_ua);
static ssize_t die_temp_decic_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return j10_show(dev, J10_TDIE, buf);
}
static DEVICE_ATTR_ADMIN_RO(die_temp_decic);
static struct attribute *j10_attrs[] = {
	&dev_attr_live_status.attr,
	&dev_attr_battery_voltage_uv.attr,
	&dev_attr_battery_current_ua.attr,
	&dev_attr_die_temp_decic.attr,
	NULL,
};
ATTRIBUTE_GROUPS(j10);

static int j10_probe(struct i2c_client *c)
{
	struct power_supply_config cfg = { .attr_grp = j10_groups, .no_wakeup_source = true };
	struct device_node *np;
	struct power_supply *psy;
	struct pump_status s;
	struct j10_pump *p;
	u32 sense;
	bool ok;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	np = of_find_node_by_path(J10_NODE);
	ok = np && c->dev.of_node == np && of_device_is_available(np) &&
		of_device_is_compatible(np, "ti,bq2597x-standalone") &&
		!of_property_read_u32(np, "ti,bq2597x,sense-resistor-mohm", &sense) &&
		sense == 5;
	of_node_put(np);
	if (!ok)
		return -ENODEV;
	psy = power_supply_get_by_name(J10_SUPPLY);
	if (psy) {
		power_supply_put(psy);
		return -EBUSY;
	}
	ret = j10_live(c, &s);
	if (ret)
		return ret;

	p = devm_kzalloc(&c->dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	mutex_init(&p->lock);
	p->client = c;
	i2c_set_clientdata(c, p);
	cfg.drv_data = p;
	psy = devm_power_supply_register(&c->dev, &j10_desc, &cfg);
	return PTR_ERR_OR_ZERO(psy);
}

static int j10_prepare(struct device *dev)
{
	struct j10_pump *p = dev_get_drvdata(dev);

	mutex_lock(&p->lock);
	p->suspended = true;
	mutex_unlock(&p->lock);
	return 0;
}

static void j10_complete(struct device *dev)
{
	struct j10_pump *p = dev_get_drvdata(dev);

	mutex_lock(&p->lock);
	p->suspended = false;
	mutex_unlock(&p->lock);
}

static const struct dev_pm_ops j10_pm = {
	.prepare = j10_prepare,
	.complete = j10_complete,
};

static const struct of_device_id j10_match[] = {
	{ .compatible = "ti,bq2597x-standalone" },
	{}
};
static struct i2c_driver j10_driver = {
	.driver = {
		.name = "j10-bq25968",
		.of_match_table = j10_match,
		.pm = pm_sleep_ptr(&j10_pm),
	},
	.probe = j10_probe,
};
module_i2c_driver(j10_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Read-only Cezanne BQ25968 standalone charge pump power supply");
