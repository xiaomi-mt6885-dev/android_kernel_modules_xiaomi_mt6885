// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne charge pump status monitor. Do not bind or reconfigure the client. */
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include "sample.h"

#define PUMP_PATH "/i2c9@11CB1000/bq2597x-standalone@66"

static int pump_read(struct pump_status *s)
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
		else if (!client->dev.driver)
			ret = pump_sample(client, s);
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
	int ret = pump_read(&s);

	return ret ?: pump_format(buf, &s);
}

static const struct kernel_param_ops pump_ops = {
	.get = pump_get,
};
module_param_cb(status, &pump_ops, NULL, 0444);
MODULE_PARM_DESC(status, "Read live J10 charge pump status and fault bits");

static int __init pump_init(void)
{
	struct pump_status s;
	int ret = pump_read(&s);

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
