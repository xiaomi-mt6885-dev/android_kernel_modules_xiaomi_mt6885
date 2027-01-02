// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne MAINAF and SUB2AF. External power and explicit lens selection. */
#include <linux/compat.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/uaccess.h>

#include "af-abi.h"
#include "af-core.h"

#define J10_FAN "/i2c7@11D03000/onsemi,ldo@35"
#define J10_LENS "/camera_af_hw_node"

struct j10_af {
	struct mutex lock;
	struct miscdevice misc;
	struct i2c_client *wire;
	struct af_state af;
	const char *node, *model;
	int adapter;
	bool open, suspended;
};

static char main_model[32], sub2_model[32];
module_param_string(main_model, main_model, sizeof(main_model), 0400);
module_param_string(sub2_model, sub2_model, sizeof(sub2_model), 0400);
MODULE_PARM_DESC(main_model, "Verified MAINAF model, DW9800AF or DW9714AF");
MODULE_PARM_DESC(sub2_model, "Verified SUB2AF model, DW9800AF or DW9714AF");

static enum af_model af_model_id(const char *name)
{
	if (!strcmp(name, "DW9800AF"))
		return AF_9800;
	if (!strcmp(name, "DW9714AF"))
		return AF_9714;
	return AF_UNSET;
}

/* Use the existing provider's uncached map while it is bound. The actual
 * camera owner must hold its LDO vote and sensor power through the ioctl.
 */
static int af_power_check(void *priv)
{
	struct j10_af *s = priv;
	struct i2c_client *fan;
	struct device_node *np;
	struct regmap *map;
	u32 a, b, sel;
	int ret = -ENODEV;

	np = of_find_node_by_path(J10_FAN);
	if (!np)
		return ret;
	fan = of_find_i2c_device_by_node(np);
	of_node_put(np);
	if (!fan)
		return ret;
	if (!device_trylock(&fan->dev)) {
		ret = -EAGAIN;
		goto put;
	}
	if (fan->addr != 0x35 || fan->adapter->nr != 7 ||
	    !device_is_bound(&fan->dev) || strcmp(dev_driver_string(&fan->dev), "cez-fan53870"))
		goto unlock;
	map = dev_get_regmap(&fan->dev, NULL);
	if (!map)
		goto unlock;
	ret = regmap_read(map, 0x03, &a);
	if (!ret)
		ret = regmap_read(map, s->af.sub2 ? 0x09 : 0x0a, &sel);
	if (!ret)
		ret = regmap_read(map, 0x03, &b);
	if (!ret)
		ret = af_voltage(s->af.sub2, a, sel, b);
unlock:
	device_unlock(&fan->dev);
put:
	put_device(&fan->dev);
	return ret;
}

static int af_write(void *priv, const u8 *msg, unsigned int len)
{
	struct j10_af *s = priv;

	return i2c_master_send(s->wire, msg, len);
}

static void af_wait(void *priv, unsigned int usec)
{
	usleep_range(usec, usec + usec / 10);
}

static int af_open(struct inode *inode, struct file *file)
{
	struct j10_af *s = container_of(file->private_data, struct j10_af, misc);
	int ret = 0;

	mutex_lock(&s->lock);
	if (!s->wire || s->suspended)
		ret = -ENODEV;
	else if (s->open)
		ret = -EBUSY;
	else {
		s->af = (struct af_state){ .macro = AF_DAC_MAX, .sub2 = s->adapter == 8 };
		s->open = true;
		file->private_data = s;
	}
	mutex_unlock(&s->lock);
	return ret;
}

static int af_release(struct inode *inode, struct file *file)
{
	struct j10_af *s = file->private_data;

	mutex_lock(&s->lock);
	af_disarm(&s->af);
	s->open = false;
	mutex_unlock(&s->lock);
	return 0;
}

static long af_call(struct j10_af *s, unsigned int cmd, unsigned long arg)
{
	const struct af_transport bus = {
		.priv = s, .power = af_power_check, .send = af_write, .delay = af_wait,
	};
	struct af_state *af = &s->af;
	struct j10_motor_name name;
	struct j10_motor_info info = {};
	void __user *user = (void __user *)arg;
	int ret;

	switch (cmd) {
	case J10_AF_MODEL:
	case J10_AF_GETMODEL:
		if (cmd == J10_AF_MODEL) {
			af->model = AF_UNSET;
			af_disarm(af);
		}
		if (copy_from_user(&name, user, sizeof(name)))
			return -EFAULT;
		if (strncmp(name.name, s->model, sizeof(name.name)))
			return -ENODEV;
		if (cmd == J10_AF_MODEL) {
			af->model = af_model_id(s->model);
		} else {
			memset(&name, 0, sizeof(name));
			strscpy(name.name, af_model_id(s->model) == AF_9800 ?
				"dw9800af" : "dw9714af", sizeof(name.name));
			if (copy_to_user(user, &name, sizeof(name)))
				return -EFAULT;
		}
		return 1;
	case J10_AF_INIT:
		af_disarm(af);
		return 0;
	case J10_AF_POWER:
		af_disarm(af);
		if (!arg)
			return 0;
		if (arg != 1)
			return -EINVAL;
		if (!af->model)
			return -ENODEV;
		return af_arm(af, &bus);
	case J10_AF_INF:
		if (arg > af->macro)
			return -EINVAL;
		af->inf = arg;
		return 0;
	case J10_AF_MACRO:
		if (arg > AF_DAC_MAX || arg < af->inf)
			return -EINVAL;
		af->macro = arg;
		return 0;
	case J10_AF_MOVE:
		return af_move(af, &bus, arg);
	case J10_AF_PARK:
		return af_park(af, &bus);
	case J10_AF_INFO:
		if (!af->powered || !af->known)
			return -ENODATA;
		ret = af_power_check(s);
		if (ret) {
			af_disarm(af);
			return ret;
		}
		info.position = af->pos;
		info.macro = af->macro;
		info.inf = af->inf;
		info.opened = 1;
		return copy_to_user(user, &info, sizeof(info)) ? -EFAULT : 0;
	default:
		return -ENOTTY;
	}
}

static long af_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct j10_af *s = file->private_data;
	long ret;

	mutex_lock(&s->lock);
	if (!s->open || !s->wire)
		ret = -ENODEV;
	else if (s->suspended)
		ret = -EHOSTDOWN;
	else
		ret = af_call(s, cmd, arg);
	mutex_unlock(&s->lock);
	return ret;
}

static const struct file_operations af_ops = {
	.owner = THIS_MODULE,
	.open = af_open,
	.release = af_release,
	.unlocked_ioctl = af_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl = compat_ptr_ioctl,
#endif
};

static struct j10_af main_af = {
	.misc = { .minor = MISC_DYNAMIC_MINOR, .name = "MAINAF", .fops = &af_ops, .mode = 0600 },
	.node = "/i2c2@11D01000/camera_main_af@18",
	.model = main_model, .adapter = 2,
};
static struct j10_af sub2_af = {
	.misc = { .minor = MISC_DYNAMIC_MINOR, .name = "SUB2AF", .fops = &af_ops, .mode = 0600 },
	.node = "/i2c8@11D04000/camera_sub_two_af@18",
	.model = sub2_model, .adapter = 8,
};

static bool af_links(struct j10_af *s, struct device_node *client)
{
	bool sub = s->adapter == 8;
	const char *supply = sub ? "vcamtaf-supply" : "vcamwaf-supply";
	struct device_node *np, *lens, *fan, *rail, *ref;
	const char *name;
	u32 init;
	bool ok;

	np = of_find_node_by_path(s->node);
	lens = of_find_node_by_path(J10_LENS);
	fan = of_find_node_by_path(J10_FAN);
	rail = of_find_node_by_path(sub ? J10_FAN "/on,fan53870@5" : J10_FAN "/on,fan53870@6");
	ref = lens ? of_parse_phandle(lens, supply, 0) : NULL;
	ok = np && np == client && of_device_is_available(np) &&
	     lens && of_device_is_available(lens) &&
	     of_device_is_compatible(lens, "mediatek,camera_af_lens") &&
	     of_property_count_u32_elems(lens, supply) == 1 &&
	     fan && of_device_is_available(fan) && of_device_is_compatible(fan, "onsemi,fan53870") &&
	     rail && ref == rail && of_device_is_available(rail) &&
	     !of_property_read_string(rail, "regulator-name", &name) &&
	     !strcmp(name, sub ? "fan53870-l6" : "fan53870-l7") &&
	     !of_property_read_u32(rail, "init-voltage", &init) && init == 2800000;
	of_node_put(ref);
	of_node_put(rail);
	of_node_put(fan);
	of_node_put(lens);
	of_node_put(np);
	return ok;
}

static int af_probe(struct i2c_client *client)
{
	struct j10_af *s = (void *)i2c_get_match_data(client);
	struct i2c_client *wire;
	int ret;

	if (!s || !af_model_id(s->model) || client->addr != 0x18 ||
	    client->adapter->nr != s->adapter || !af_links(s, client->dev.of_node) ||
	    !i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -ENODEV;
	/* Reserve the shifted address without transmitting or changing the
	 * original DT client. An existing owner must prevent a second bind.
	 */
	wire = devm_i2c_new_dummy_device(&client->dev, client->adapter, AF_ADDR);
	if (IS_ERR(wire))
		return PTR_ERR(wire);
	mutex_lock(&s->lock);
	if (s->open || s->wire) {
		mutex_unlock(&s->lock);
		return -EBUSY;
	}
	s->wire = wire;
	s->suspended = false;
	s->misc.parent = &client->dev;
	i2c_set_clientdata(client, s);
	mutex_unlock(&s->lock);
	ret = misc_register(&s->misc);
	if (ret) {
		mutex_lock(&s->lock);
		s->wire = NULL;
		mutex_unlock(&s->lock);
	}
	return ret;
}

static void af_remove(struct i2c_client *client)
{
	struct j10_af *s = i2c_get_clientdata(client);

	mutex_lock(&s->lock);
	af_disarm(&s->af);
	s->wire = NULL;
	mutex_unlock(&s->lock);
	misc_deregister(&s->misc);
}

static int af_sleep(struct device *dev)
{
	struct j10_af *s = dev_get_drvdata(dev);

	mutex_lock(&s->lock);
	s->suspended = true;
	af_disarm(&s->af);
	mutex_unlock(&s->lock);
	return 0;
}

static int af_wake(struct device *dev)
{
	struct j10_af *s = dev_get_drvdata(dev);

	mutex_lock(&s->lock);
	s->suspended = false;
	mutex_unlock(&s->lock);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(af_pm, af_sleep, af_wake);

static const struct of_device_id j10_matches[] = {
	{ .compatible = "mediatek,camera_main_af", .data = &main_af },
	{ .compatible = "mediatek,camera_sub_two_af", .data = &sub2_af },
	{}
};

static struct i2c_driver j10_driver = {
	.driver = { .name = "j10-af", .of_match_table = j10_matches, .pm = pm_sleep_ptr(&af_pm) },
	.probe = af_probe,
	.remove = af_remove,
};

static int __init j10_af_init(void)
{
	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	if ((!*main_model && !*sub2_model) || (*main_model && !af_model_id(main_model)) ||
	    (*sub2_model && !af_model_id(sub2_model)))
		return -EINVAL;
	mutex_init(&main_af.lock);
	mutex_init(&sub2_af.lock);
	return i2c_add_driver(&j10_driver);
}

static void __exit j10_af_exit(void)
{
	i2c_del_driver(&j10_driver);
}
module_init(j10_af_init);
module_exit(j10_af_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MAINAF and SUB2AF external-power VCM bridge");
