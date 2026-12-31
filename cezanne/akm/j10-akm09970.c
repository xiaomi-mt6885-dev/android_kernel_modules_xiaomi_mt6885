// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cezanne pop-up camera Hall sensor, Linux 6.18.
 * Based on drivers/misc/mediatek/akm09970.c
 * Copyright (c) 2018-2019, Linux Foundation. All rights reserved.
 * Copyright (C) 2021 XiaoMi, Inc.
 */
#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/gpio.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of_gpio.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>
#include "akm09970.h"

static_assert(sizeof(struct akm09970_platform_data) == 11);

struct akm {
	struct device dev;
	struct cdev cdev;
	struct i2c_client *client;
	struct gpio_desc *reset;
	int irq;

	/* control may wait for IRQ and work. Neither takes control. */
	struct mutex control;
	unsigned int users;
	u8 hz;
	bool active, running, suspended, dead;

	/* Protect the entire two-byte status and three-axis sample. */
	struct mutex sample;
	u8 data[AKM_SENSOR_DATA_SIZE];
	bool valid;
	atomic_t ready;
	wait_queue_head_t wait;
	struct delayed_work first;
};

static const struct class akm_class = { .name = AKM09970_CLASS_NAME };
static dev_t akm_devt;

static int akm_identify(struct i2c_client *client)
{
	u8 id[AKM_SENSOR_INFO_SIZE];
	int ret;

	ret = i2c_smbus_read_i2c_block_data(client, AK09970_REG_WIA, sizeof(id), id);
	if (ret < 0)
		return ret;
	if (ret != sizeof(id))
		return -EIO;
	if (id[0] != AK09970_WIA1_VALUE || id[1] != AK09970_WIA2_VALUE)
		return -ENODEV;
	return 0;
}

/* Xiaomi's API supplies Hz. The original driver defaults to 100 below 20. */
static u8 akm_mode(u8 hz)
{
	if (hz >= 100 || hz < 20)
		return AK09970_MODE_CONTINUOUS_100HZ;
	if (hz >= 50)
		return AK09970_MODE_CONTINUOUS_50HZ;
	return AK09970_MODE_CONTINUOUS_20HZ;
}

static int akm_fetch(struct akm *a)
{
	u8 data[AKM_SENSOR_DATA_SIZE];
	int ret;

	ret = i2c_smbus_read_i2c_block_data(a->client, AK09970_REG_ST_XYZ,
					    sizeof(data), data);
	if (ret < 0)
		return ret;
	if (ret != sizeof(data) || AKM_ERRADC_IS_HIGH(data[0]) ||
	    AKM_ERRXY_IS_HIGH(data[1]))
		return -EIO;

	memcpy(a->data, data, sizeof(data));
	a->valid = true;
	atomic_set(&a->ready, 1);
	wake_up_interruptible(&a->wait);
	return 0;
}

static irqreturn_t akm_irq(int irq, void *data)
{
	struct akm *a = data;
	int ret;

	mutex_lock(&a->sample);
	ret = akm_fetch(a);
	mutex_unlock(&a->sample);
	if (ret)
		dev_warn_ratelimited(&a->client->dev, "Hall sample failed: %d\n", ret);
	return IRQ_HANDLED;
}

/* Clear an already asserted DRDY if the first falling edge was missed. */
static void akm_first(struct work_struct *work)
{
	struct akm *a = container_of(to_delayed_work(work), struct akm, first);

	mutex_lock(&a->sample);
	if (!a->valid && akm_fetch(a))
		schedule_delayed_work(&a->first, msecs_to_jiffies(500));
	mutex_unlock(&a->sample);
}

static void akm_reset(struct akm *a)
{
	gpiod_set_raw_value_cansleep(a->reset, 0);
	usleep_range(50, 100);
	gpiod_set_raw_value_cansleep(a->reset, 1);
	usleep_range(100, 200);
}

/* Called with control held. Stop both producers before asserting reset. */
static int akm_run(struct akm *a, bool run)
{
	int ret;

	if (run == a->running)
		return 0;

	if (run) {
		akm_reset(a);
		ret = i2c_smbus_write_byte_data(a->client, AK09970_MODE_REG,
						akm_mode(a->hz));
		if (ret < 0) {
			gpiod_set_raw_value_cansleep(a->reset, 0);
			return ret;
		}
		a->running = true;
		enable_irq(a->irq);
		schedule_delayed_work(&a->first, msecs_to_jiffies(500));
		return 0;
	}

	disable_irq(a->irq);
	cancel_delayed_work_sync(&a->first);
	ret = i2c_smbus_write_byte_data(a->client, AK09970_MODE_REG,
					AK09970_MODE_POWERDOWN);
	gpiod_set_raw_value_cansleep(a->reset, 0);
	a->running = false;
	mutex_lock(&a->sample);
	memset(a->data, 0, sizeof(a->data));
	a->valid = false;
	atomic_set(&a->ready, 0);
	mutex_unlock(&a->sample);
	return ret;
}

static int akm_active(struct akm *a, bool active)
{
	int ret;

	if (a->dead)
		return -ENODEV;
	ret = akm_run(a, active && !a->suspended);
	a->active = active && !ret;
	return ret;
}

static int akm_open(struct inode *inode, struct file *file)
{
	struct akm *a = container_of(inode->i_cdev, struct akm, cdev);

	guard(mutex)(&a->control);
	if (a->dead)
		return -ENODEV;
	a->users++;
	file->private_data = a;
	return 0;
}

static int akm_close(struct inode *inode, struct file *file)
{
	struct akm *a = file->private_data;

	guard(mutex)(&a->control);
	if (!--a->users)
		akm_active(a, false);
	return 0;
}

static __poll_t akm_poll(struct file *file, poll_table *pt)
{
	struct akm *a = file->private_data;

	poll_wait(file, &a->wait, pt);
	if (READ_ONCE(a->dead))
		return EPOLLHUP | EPOLLERR;
	if (atomic_xchg(&a->ready, 0))
		return EPOLLIN | EPOLLRDNORM;
	return 0;
}

static long akm_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct akm *a = file->private_data;
	struct akm09970_platform_data p = {};
	void __user *user = (void __user *)arg;

	if (cmd == AKM_IOC_SET_ACTIVE || cmd == AKM_IOC_SET_MODE) {
		if (copy_from_user(&p, user, sizeof(p)))
			return -EFAULT;
	}

	scoped_guard(mutex, &a->control) {
		if (a->dead)
			return -ENODEV;
		switch (cmd) {
		case AKM_IOC_SET_ACTIVE:
			return akm_active(a, !!p.sensor_state);
		case AKM_IOC_SET_MODE:
			a->hz = p.sensor_mode;
			return 0; /* takes effect on next activation */
		case AKM_IOC_GET_SENSEDATA:
			mutex_lock(&a->sample);
			memcpy(p.data, a->data, sizeof(p.data));
			mutex_unlock(&a->sample);
			break;
		case AKM_IOC_GET_SENSSMR:
			p.sensor_smr = 0;
			break;
		default:
			return -ENOTTY;
		}
		p.sensor_mode = a->hz;
		p.sensor_state = a->running;
	}
	return copy_to_user(user, &p, sizeof(p)) ? -EFAULT : 0;
}

static const struct file_operations akm_fops = {
	.owner = THIS_MODULE,
	.open = akm_open,
	.release = akm_close,
	.poll = akm_poll,
	.unlocked_ioctl = akm_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static ssize_t chip_rev_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	/* Publication is conditional on both WIA bytes matching. */
	return sysfs_emit(buf, "%x,%x\n", AK09970_WIA1_VALUE, AK09970_WIA2_VALUE);
}
static DEVICE_ATTR_RO(chip_rev);

static ssize_t debug_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct akm *a = container_of(dev, struct akm, dev);

	guard(mutex)(&a->sample);
	return sysfs_emit(buf, "X:%d, Y:%d, Z:%d\n", (s16)get_unaligned_be16(a->data + 2),
			  (s16)get_unaligned_be16(a->data + 4),
			  (s16)get_unaligned_be16(a->data + 6));
}

static ssize_t debug_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct akm *a = container_of(dev, struct akm, dev);
	unsigned int val;
	int ret;

	if (kstrtouint(buf, 10, &val))
		return -EINVAL;
	guard(mutex)(&a->control);
	ret = akm_active(a, val == 10);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(debug);

static struct attribute *akm_attrs[] = {
	&dev_attr_chip_rev.attr,
	&dev_attr_debug.attr,
	NULL,
};
ATTRIBUTE_GROUPS(akm);

/*
 * The unmodified J10 DT does not use reset-gpios or irq-gpios. Resolve
 * its legacy properties through the provider and check the local offset
 * before claiming anything. In particular, 0x2002 is not a GPIO polarity.
 */
static int akm_pin(struct device_node *np, const char *key, u32 offset, u32 flags)
{
	struct of_phandle_args args;
	bool ok;
	int ret;

	ret = of_parse_phandle_with_args(np, key, "#gpio-cells", 0, &args);
	if (ret)
		return ret;
	ok = of_device_is_compatible(args.np, "mediatek,mt6885-pinctrl") &&
	     args.args_count == 2 && args.args[0] == offset && args.args[1] == flags;
	of_node_put(args.np);
	if (!ok)
		return -EINVAL;
	return of_get_named_gpio(np, key, 0);
}

static int akm_pins(struct akm *a)
{
	struct device *dev = &a->client->dev;
	struct device_node *np = dev->of_node;
	int reset, intr, ret;

	reset = akm_pin(np, "akm,gpio-reset", 27, 0);
	if (reset < 0)
		return reset;
	intr = akm_pin(np, "akm,gpio-irq", 0, 0x2002);
	if (intr < 0)
		return intr;

	ret = devm_gpio_request_one(dev, reset, GPIOF_OUT_INIT_LOW, "akm09970-reset");
	if (ret)
		return ret;
	a->reset = gpio_to_desc(reset);

	ret = devm_gpio_request_one(dev, intr, GPIOF_IN, "akm09970-irq");
	if (ret)
		return ret;
	a->irq = gpio_to_irq(intr);
	if (a->irq <= 0)
		return a->irq ?: -EINVAL;
	return 0;
}

static void akm_release(struct device *dev)
{
	kfree(container_of(dev, struct akm, dev));
}

static void akm_detach(struct akm *a)
{
	mutex_lock(&a->control);
	WRITE_ONCE(a->dead, true);
	akm_run(a, false);
	mutex_unlock(&a->control);
	wake_up_interruptible(&a->wait);
	free_irq(a->irq, a);
}

static int akm_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct device_node *parent;
	struct akm *a;
	u32 hz, base;
	int ret;

	if (client->addr != 0x0d || !dev->of_node)
		return -ENODEV;
	parent = of_get_parent(dev->of_node);
	ret = of_property_read_u32_index(parent, "reg", 1, &base);
	of_node_put(parent);
	if (ret || base != 0x11cb1000)
		return -ENODEV;
	if (!i2c_check_functionality(client->adapter,
				     I2C_FUNC_SMBUS_READ_I2C_BLOCK |
				     I2C_FUNC_SMBUS_WRITE_BYTE_DATA))
		return -EOPNOTSUPP;
	ret = of_property_read_u32(dev->of_node, "akm,measure-freq-hz", &hz);
	if (ret || hz != 100)
		return -EINVAL;

	/* cdev_device_add keeps the allocation alive for open descriptors. */
	a = kzalloc(sizeof(*a), GFP_KERNEL);
	if (!a)
		return -ENOMEM;
	device_initialize(&a->dev);
	a->dev.devt = akm_devt;
	a->dev.class = &akm_class;
	a->dev.groups = akm_groups;
	a->dev.release = akm_release;
	ret = dev_set_name(&a->dev, AKM09970_DRV_NAME);
	if (ret)
		goto put;
	cdev_init(&a->cdev, &akm_fops);
	a->cdev.owner = THIS_MODULE;
	a->client = client;
	a->hz = hz;
	mutex_init(&a->control);
	mutex_init(&a->sample);
	init_waitqueue_head(&a->wait);
	INIT_DELAYED_WORK(&a->first, akm_first);

	ret = akm_pins(a);
	if (ret)
		goto put;
	akm_reset(a);
	ret = akm_identify(client);
	gpiod_set_raw_value_cansleep(a->reset, 0);
	if (ret)
		goto put;
	ret = request_threaded_irq(a->irq, NULL, akm_irq, IRQF_TRIGGER_FALLING |
				    IRQF_ONESHOT | IRQF_NO_AUTOEN, "akm09970_irq", a);
	if (ret)
		goto put;

	ret = cdev_device_add(&a->cdev, &a->dev);
	if (ret) {
		akm_detach(a);
		goto put;
	}
	i2c_set_clientdata(client, a);
	dev_info(dev, "AKM09970 Hall sensor detected, IRQ %d\n", a->irq);
	return 0;
put:
	put_device(&a->dev);
	return dev_err_probe(dev, ret, "AKM09970 probe failed\n");
}

static void akm_remove(struct i2c_client *client)
{
	struct akm *a = i2c_get_clientdata(client);

	akm_detach(a);
	cdev_device_del(&a->cdev, &a->dev);
	put_device(&a->dev);
}

static int akm_suspend(struct device *dev)
{
	struct akm *a = i2c_get_clientdata(to_i2c_client(dev));

	guard(mutex)(&a->control);
	a->suspended = true;
	/* Reset holds the sensor off even if the final I2C write fails. */
	if (akm_run(a, false))
		dev_warn(dev, "power down failed, reset held low\n");
	return 0;
}

static int akm_resume(struct device *dev)
{
	struct akm *a = i2c_get_clientdata(to_i2c_client(dev));

	guard(mutex)(&a->control);
	a->suspended = false;
	return akm_active(a, a->active);
}

static DEFINE_SIMPLE_DEV_PM_OPS(akm_pm, akm_suspend, akm_resume);

static const struct of_device_id akm_match[] = {
	{ .compatible = "akm,akm09970" },
	{}
};

static struct i2c_driver akm_driver = {
	.driver = {
		.name = AKM09970_DRV_NAME,
		.of_match_table = akm_match,
		.pm = pm_sleep_ptr(&akm_pm),
	},
	.probe = akm_probe,
	.remove = akm_remove,
};

static int __init akm_init(void)
{
	int ret;

	ret = alloc_chrdev_region(&akm_devt, 0, 1, AKM09970_DRV_NAME);
	if (ret)
		return ret;
	ret = class_register(&akm_class);
	if (ret)
		goto free;
	ret = i2c_add_driver(&akm_driver);
	if (!ret)
		return 0;
	class_unregister(&akm_class);
free:
	unregister_chrdev_region(akm_devt, 1);
	return ret;
}
module_init(akm_init);

static void __exit akm_exit(void)
{
	i2c_del_driver(&akm_driver);
	class_unregister(&akm_class);
	unregister_chrdev_region(akm_devt, 1);
}
module_exit(akm_exit);

MODULE_DESCRIPTION("Xiaomi Cezanne AKM09970 Hall sensor");
MODULE_LICENSE("GPL");
