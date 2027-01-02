// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne charge pump status monitor. Do not bind or reconfigure the client. */
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include "telemetry.h"

#define PUMP_PATH "/i2c9@11CB1000/bq2597x-standalone@66"

static int pump_read(struct pump_status *s, const struct pump_channel *ch, int *value)
{
	struct device_node *node;
	struct i2c_client *client;
	int ret = -ENODEV;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	node = of_find_node_by_path(PUMP_PATH);
	if (!node)
		return -ENODEV;
	if (!of_device_is_available(node) ||
	    !of_device_is_compatible(node, "ti,bq2597x-standalone"))
		goto put_node;
	client = of_find_i2c_device_by_node(node);
	if (!client)
		goto put_node;

	/* Exclude driver probe/removal while looking at the unbound device. */
	ret = -EBUSY;
	if (device_trylock(&client->dev)) {
		if (!device_is_registered(&client->dev) || client->dev.of_node != node)
			ret = -ENODEV;
		else if (!client->dev.driver) {
			ret = pump_sample(client, s);
			if (!ret && ch)
				ret = pump_adc_read(client, s, ch, value);
		}
		device_unlock(&client->dev);
	}
	put_device(&client->dev);
put_node:
	of_node_put(node);
	return ret;
}

static int pump_get(char *buf, const struct kernel_param *kp)
{
	struct pump_status s;
	int ret = pump_read(&s, NULL, NULL);

	return ret ?: pump_format(buf, &s);
}

static const struct kernel_param_ops pump_ops = {
	.get = pump_get,
};
module_param_cb(status, &pump_ops, NULL, 0444);
MODULE_PARM_DESC(status, "Read live J10 charge pump status and fault bits");

static int pump_alarm_get(char *buf, const struct kernel_param *kp)
{
	struct pump_status s;
	int ret = pump_read(&s, NULL, NULL);

	return ret ?: pump_format_alarms(buf, s.alarms);
}

static const struct kernel_param_ops alarm_ops = {
	.get = pump_alarm_get,
};
module_param_cb(alarms, &alarm_ops, NULL, 0444);
MODULE_PARM_DESC(alarms, "Live J10 alarm bits and ADC conversion status");

static int pump_adc_get(char *buf, const struct kernel_param *kp)
{
	struct pump_status s;
	int value, ret;

	ret = pump_read(&s, kp->arg, &value);
	return ret ?: sysfs_emit(buf, "%d\n", value);
}

static const struct kernel_param_ops adc_ops = {
	.get = pump_adc_get,
};

#define PUMP_ADC(name, addr, chan, presence, thermal) \
	static struct pump_channel pump_##name = { \
		BQ2597X_REG_##addr, BQ2597X_##chan##_ADC_DIS_MASK, presence, thermal, \
	}; \
	module_param_cb(name, &adc_ops, &pump_##name, 0400)

PUMP_ADC(ibus_ma, 16, IBUS, BQ2597X_ADAPTER_INSERT_STAT_MASK, 0);
PUMP_ADC(vbus_mv, 18, VBUS, BQ2597X_ADAPTER_INSERT_STAT_MASK, 0);
PUMP_ADC(vac_mv, 1A, VAC, BQ2597X_ADAPTER_INSERT_STAT_MASK, 0);
PUMP_ADC(vout_mv, 1C, VOUT, BQ2597X_VBAT_INSERT_STAT_MASK, 0);
PUMP_ADC(vbat_mv, 1E, VBAT, BQ2597X_VBAT_INSERT_STAT_MASK, 0);
PUMP_ADC(ibat_ma, 20, IBAT, BQ2597X_VBAT_INSERT_STAT_MASK, 0);
PUMP_ADC(tsbus_raw, 22, TSBUS, BQ2597X_ADAPTER_INSERT_STAT_MASK, BQ2597X_TSBUS_DIS_MASK);
PUMP_ADC(tsbat_raw, 24, TSBAT, BQ2597X_VBAT_INSERT_STAT_MASK, BQ2597X_TSBAT_DIS_MASK);
PUMP_ADC(tdie_decic, 26, TDIE, 0, BQ2597X_TDIE_DIS_MASK);

static int __init pump_init(void)
{
	struct pump_status s;
	int ret = pump_read(&s, NULL, NULL);

	if (ret)
		return ret;
	pr_info("j10-bq2597x: %s id=%#x charge_en=%d int_stat=%#x fault_stat=%#x\n",
		s.model, s.id, !!(s.ctrl & BQ2597X_CHG_EN_MASK), s.alarms, s.faults);
	return 0;
}
module_init(pump_init);

static void __exit pump_exit(void) {}
module_exit(pump_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Read-only J10 BQ25970/BQ25968/SC8551 charge pump monitor");
