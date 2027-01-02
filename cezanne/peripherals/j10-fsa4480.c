// SPDX-License-Identifier: GPL-2.0-only
/* J10 register sequence from stock drivers/misc/fsa4480.c. */
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/regmap.h>
#include <linux/usb/typec_altmode.h>
#include <linux/usb/typec_mux.h>

#define FSA_ID		0x00
#define FSA_SETTINGS	0x04
#define FSA_CONTROL	0x05
#define FSA_STATUS	0x06
#define FSA_FUNCTION	0x12
#define FSA_JACK	0x17
#define FSA_DETECTION	0x18

struct j10_fsa {
	struct device *dev;
	struct regmap *map;
	struct typec_mux_dev *mux;
	struct pinctrl *pins;
	struct pinctrl_state *uart_on, *uart_off;
	struct mutex lock;
	struct delayed_work detect;
	bool audio, restore, stopped;
};

static int restore_usb(struct j10_fsa *fsa)
{
	int ret, err;

	fsa->audio = false;
	cancel_delayed_work(&fsa->detect);
	/* Attempt to release the lines even when jack detection failed. */
	ret = regmap_write(fsa->map, FSA_FUNCTION, 0x48);
	err = regmap_write(fsa->map, FSA_SETTINGS, 0x80);
	if (!err)
		err = regmap_write(fsa->map, FSA_CONTROL, 0x18);
	if (!err) {
		usleep_range(50, 60);
		err = regmap_write(fsa->map, FSA_SETTINGS, 0x98);
	}
	if (!err)
		err = pinctrl_select_state(fsa->pins, fsa->uart_on);
	fsa->restore = ret || err;
	return ret ?: err;
}

/* Do the 200 ms jack check outside TCPM's state machine lock. */
static void detect_jack(struct work_struct *work)
{
	struct j10_fsa *fsa = container_of(to_delayed_work(work), struct j10_fsa, detect);
	unsigned int det, jack;
	int ret;

	mutex_lock(&fsa->lock);
	if (!fsa->audio || fsa->stopped || delayed_work_pending(&fsa->detect))
		goto out;
	ret = regmap_read(fsa->map, FSA_DETECTION, &det);
	if (!ret)
		ret = regmap_read(fsa->map, FSA_JACK, &jack);
	if (!ret && (det & BIT(2)) && (jack & BIT(1))) {
		ret = regmap_clear_bits(fsa->map, FSA_CONTROL, BIT(1));
		if (!ret) {
			usleep_range(50, 60);
			ret = regmap_set_bits(fsa->map, FSA_SETTINGS, BIT(1));
		}
	}
	if (ret)
		dev_err(fsa->dev, "jack readout failed %d, USB restore %d\n", ret,
			restore_usb(fsa));
out:
	mutex_unlock(&fsa->lock);
}

static int j10_mux_set(struct typec_mux_dev *mux, struct typec_mux_state *state)
{
	struct j10_fsa *fsa = typec_mux_get_drvdata(mux);
	int ret = 0;

	mutex_lock(&fsa->lock);
	if (fsa->stopped) {
		ret = -ENODEV;
		goto out;
	}
	if (state->alt || state->mode != TYPEC_MODE_AUDIO) {
		if (fsa->restore)
			ret = restore_usb(fsa);
		goto out;
	}
	if (fsa->audio)
		goto out;
	ret = pinctrl_select_state(fsa->pins, fsa->uart_off);
	if (ret)
		goto out;
	fsa->restore = true;
	ret = regmap_write(fsa->map, FSA_SETTINGS, 0x9f);
	if (!ret)
		ret = regmap_write(fsa->map, FSA_CONTROL, 0x00);
	if (!ret)
		ret = regmap_write(fsa->map, FSA_FUNCTION, 0x49);
	if (ret) {
		if (restore_usb(fsa))
			dev_err(fsa->dev, "failed to restore USB after switch error\n");
		goto out;
	}
	fsa->audio = true;
	mod_delayed_work(system_wq, &fsa->detect, msecs_to_jiffies(200));
out:
	mutex_unlock(&fsa->lock);
	return ret;
}

static ssize_t switch_mode_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct j10_fsa *fsa = dev_get_drvdata(dev);
	unsigned int val;
	int ret;

	mutex_lock(&fsa->lock);
	ret = regmap_read(fsa->map, FSA_STATUS, &val);
	mutex_unlock(&fsa->lock);
	if (ret)
		return ret;
	switch (val & 0xf) {
	case 0x0: return sysfs_emit(buf, "disconnected\n");
	case 0x5: return sysfs_emit(buf, "usb\n");
	case 0xa: return sysfs_emit(buf, "headset\n");
	default:  return sysfs_emit(buf, "unknown 0x%02x\n", val);
	}
}
static DEVICE_ATTR_RO(switch_mode);

static struct attribute *j10_fsa_attrs[] = {
	&dev_attr_switch_mode.attr, NULL
};
ATTRIBUTE_GROUPS(j10_fsa);

static int j10_fsa_probe(struct i2c_client *client)
{
	static const struct regmap_config cfg = {
		.reg_bits = 8, .val_bits = 8, .max_register = 0x1f,
	};
	struct device *dev = &client->dev;
	struct typec_mux_desc desc = {
		.fwnode = dev_fwnode(dev), .set = j10_mux_set,
	};
	struct j10_fsa *fsa;
	unsigned int id, status;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    client->adapter->nr != 9 || client->addr != 0x42)
		return -ENODEV;
	fsa = devm_kzalloc(dev, sizeof(*fsa), GFP_KERNEL);
	if (!fsa)
		return -ENOMEM;
	fsa->dev = dev;
	fsa->pins = devm_pinctrl_get(dev);
	if (IS_ERR(fsa->pins))
		return PTR_ERR(fsa->pins);
	fsa->uart_on = pinctrl_lookup_state(fsa->pins, "uart_enable");
	fsa->uart_off = pinctrl_lookup_state(fsa->pins, "uart_disable");
	ret = PTR_ERR_OR_ZERO(fsa->uart_on) ?: PTR_ERR_OR_ZERO(fsa->uart_off);
	if (ret)
		return ret;
	fsa->map = devm_regmap_init_i2c(client, &cfg);
	if (IS_ERR(fsa->map))
		return PTR_ERR(fsa->map);
	/* Do not reset the switch or disturb a live USB session at probe. */
	ret = regmap_read(fsa->map, FSA_ID, &id);
	if (!ret)
		ret = regmap_read(fsa->map, FSA_STATUS, &status);
	if (ret)
		return ret;
	if (id == 0xff)
		return -ENODEV;
	dev_info(dev, "device ID %#x, switch status %#x\n", id, status);
	mutex_init(&fsa->lock);
	INIT_DELAYED_WORK(&fsa->detect, detect_jack);
	i2c_set_clientdata(client, fsa);
	desc.drvdata = fsa;
	fsa->mux = typec_mux_register(dev, &desc);
	return PTR_ERR_OR_ZERO(fsa->mux);
}

static void j10_fsa_stop(struct i2c_client *client)
{
	struct j10_fsa *fsa = i2c_get_clientdata(client);

	mutex_lock(&fsa->lock);
	fsa->stopped = true;
	if (fsa->restore && restore_usb(fsa))
		dev_err(fsa->dev, "USB restore failed on shutdown\n");
	mutex_unlock(&fsa->lock);
	cancel_delayed_work_sync(&fsa->detect);
}

static void j10_fsa_remove(struct i2c_client *client)
{
	struct j10_fsa *fsa = i2c_get_clientdata(client);

	typec_mux_unregister(fsa->mux);
	j10_fsa_stop(client);
}

static const struct of_device_id fsa_ids[] = {
	{ .compatible = "mediatek,fsa4480-audioswitch" }, {}
};
MODULE_DEVICE_TABLE(of, fsa_ids);
static struct i2c_driver j10_fsa_driver = {
	.driver = { .name = "j10-fsa4480", .of_match_table = fsa_ids,
		    .dev_groups = j10_fsa_groups, .suppress_bind_attrs = true },
	.probe = j10_fsa_probe,
	.remove = j10_fsa_remove,
	.shutdown = j10_fsa_stop,
};
module_i2c_driver(j10_fsa_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne FSA4480 Type-C analog audio switch");
