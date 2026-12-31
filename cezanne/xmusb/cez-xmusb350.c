// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne XMUSB350 monitor. Leave BC1.2, DP/DM and the reset line alone. */
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>

#define XM350_STATUS	0x11
#define XM350_VIN	0x12

static ssize_t qc35_chg_type_show(struct device *dev,
				  struct device_attribute *attr, char *buf)
{
	int word = i2c_smbus_read_word_data(to_i2c_client(dev), XM350_STATUS);

	if (word < 0)
		return word;

	return sysfs_emit(buf, "%d\n", word & 0x1f);
}
static DEVICE_ATTR_RO(qc35_chg_type);

static ssize_t qc35_error_state_show(struct device *dev,
				     struct device_attribute *attr, char *buf)
{
	int word = i2c_smbus_read_word_data(to_i2c_client(dev), XM350_STATUS);

	if (word < 0)
		return word;

	return sysfs_emit(buf, "%d\n", word >> 8);
}
static DEVICE_ATTR_RO(qc35_error_state);

static ssize_t vin_raw_show(struct device *dev,
			    struct device_attribute *attr, char *buf)
{
	int code = i2c_smbus_read_word_swapped(to_i2c_client(dev), XM350_VIN);

	if (code < 0)
		return code;

	return sysfs_emit(buf, "%d\n", code);
}
static DEVICE_ATTR_RO(vin_raw);

static ssize_t vin_mv_show(struct device *dev,
			   struct device_attribute *attr, char *buf)
{
	int code = i2c_smbus_read_word_swapped(to_i2c_client(dev), XM350_VIN);

	if (code < 0)
		return code;
	/* J10 QC35_VIN uses a big-endian 10-bit ADC and a 502:62 divider. */
	if (code >= 1024)
		return -ERANGE;

	return sysfs_emit(buf, "%d\n", code * 2400 * 502 / (1024 * 62));
}
static DEVICE_ATTR_RO(vin_mv);

static struct attribute *cez_xmusb_attrs[] = {
	&dev_attr_qc35_chg_type.attr,
	&dev_attr_qc35_error_state.attr,
	&dev_attr_vin_raw.attr,
	&dev_attr_vin_mv.attr,
	NULL,
};
ATTRIBUTE_GROUPS(cez_xmusb);

static int cez_xmusb_probe(struct i2c_client *client)
{
	int status;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_device_is_compatible(client->dev.of_node, "xm,xmusb350-charger") ||
	    client->adapter->nr != 9 || client->addr != 0x35)
		return -ENODEV;
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_READ_WORD_DATA))
		return -EOPNOTSUPP;

	status = i2c_smbus_read_word_data(client, XM350_STATUS);
	if (status < 0)
		return dev_err_probe(&client->dev, status, "XMUSB350 status read failed\n");

	dev_info(&client->dev, "read-only XMUSB350 type=%d error=%d\n",
		 status & 0x1f, status >> 8);
	return 0;
}

static const struct of_device_id cez_xmusb_match[] = {
	{ .compatible = "xm,xmusb350-charger" },
	{}
};
MODULE_DEVICE_TABLE(of, cez_xmusb_match);

static struct i2c_driver cez_xmusb_driver = {
	.driver = {
		.name = "cez-xmusb350",
		.of_match_table = cez_xmusb_match,
		.dev_groups = cez_xmusb_groups,
	},
	.probe = cez_xmusb_probe,
};
module_i2c_driver(cez_xmusb_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Read-only Cezanne XMUSB350 charger detector monitor");
