// SPDX-License-Identifier: GPL-2.0-only
/* J10 low-current torch. Use the MT6360 MFD regmap, never flash or boost. */
#include <linux/compat.h>
#include <linux/delay.h>
#include <linux/kref.h>
#include <linux/leds.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/of_platform.h>
#include <linux/regmap.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>

#include "flashlight.h"

#define FLED_CURRENT(i) (0x375 + 4 * (i))
#define FLED_SELECTOR   GENMASK(4, 0)
#define FLED_EN         0x37e
#define TORCH_EN        BIT(3)
#define STROBE_EN       BIT(2)
#define CHANNEL(i)      BIT(1 - (i))
#define TORCH_MASK      (TORCH_EN | BIT(1) | BIT(0))
#define CHG_STAT        0x3e1
#define CHG_VINOVP      BIT(3)
#define FLED_STAT       0x3e9
#define FLED_SHORT(i)   BIT(7 - (i))
#define FLED_LVF        BIT(3)
#define MAX_DUTY        3
#define POLL_MS         100

struct j10_led {
	struct led_classdev led;
	struct j10_torch *torch;
	int index;
};

struct j10_torch {
	struct kref ref;
	struct mutex lock;
	struct regmap *map;
	struct delayed_work watch;
	struct miscdevice misc;
	struct j10_led leds[2];
	bool ready, suspended, stopping;
	int active;
	struct file *owner; /* NULL for LED class control */
	unsigned long expires;
	unsigned int faults;
};

struct j10_session {
	struct j10_torch *torch;
	unsigned int duty[2], timeout[2];
	bool enabled[2];
};

static void torch_free(struct kref *ref)
{
	kfree(container_of(ref, struct j10_torch, ref));
}

static int torch_fault(struct j10_torch *t, int i)
{
	unsigned int status, charger;
	int ret;

	ret = regmap_read(t->map, FLED_STAT, &status);
	if (!ret)
		ret = regmap_read(t->map, CHG_STAT, &charger);
	if (ret)
		return ret;
	if ((status & (FLED_SHORT(i) | FLED_LVF)) || (charger & CHG_VINOVP)) {
		t->faults++;
		pr_warn_ratelimited("j10-torch: channel %d fault %#x charger %#x\n",
				    i, status, charger);
		return -EIO;
	}
	return 0;
}

/* All hardware operations are serialized by lock. Keep retrying a failed off. */
static int torch_off(struct j10_torch *t)
{
	unsigned int en;
	int ret;

	if (t->active < 0)
		return 0;

	t->owner = NULL;
	t->expires = 0;
	t->stopping = true;
	ret = regmap_update_bits(t->map, FLED_EN, TORCH_MASK, 0);
	if (!ret)
		ret = regmap_read(t->map, FLED_EN, &en);
	if (!ret && (en & TORCH_MASK))
		ret = -EIO;
	if (ret) {
		pr_err_ratelimited("j10-torch: disable failed %d\n", ret);
		if (t->ready)
			mod_delayed_work(system_wq, &t->watch, msecs_to_jiffies(20));
		return ret;
	}
	t->stopping = false;
	t->active = -1;
	return 0;
}

static void torch_schedule(struct j10_torch *t)
{
	unsigned long delay = msecs_to_jiffies(POLL_MS);
	unsigned long now = jiffies;

	if (t->expires)
		delay = time_after(t->expires, now) ? min(delay, t->expires - now) : 0;
	mod_delayed_work(system_wq, &t->watch, delay);
}

static void torch_watch(struct work_struct *work)
{
	struct j10_torch *t = container_of(to_delayed_work(work), struct j10_torch, watch);

	mutex_lock(&t->lock);
	if (t->ready && t->active >= 0) {
		if (t->stopping || (t->expires && time_after_eq(jiffies, t->expires)) ||
		    torch_fault(t, t->active))
			torch_off(t);
		else
			torch_schedule(t);
	}
	mutex_unlock(&t->lock);
}

/* Require the active channel to be turned off before switching emitters. */
static int torch_on(struct j10_torch *t, int i, int duty, unsigned int timeout,
		    struct file *owner)
{
	unsigned int en, sel;
	int ret;

	if (t->stopping || (t->active >= 0 && (t->active != i || t->owner != owner)))
		return -EBUSY;
	ret = regmap_read(t->map, FLED_EN, &en);
	if (ret)
		goto fail;
	if ((en & STROBE_EN) || (t->active < 0 && (en & TORCH_MASK)))
		return -EBUSY;
	ret = torch_fault(t, i);
	if (ret)
		goto fail;

	t->active = i;
	t->owner = owner;
	ret = regmap_update_bits(t->map, FLED_CURRENT(i), FLED_SELECTOR, 2 * duty);
	if (!ret)
		ret = regmap_read(t->map, FLED_CURRENT(i), &sel);
	if (ret || (sel & FLED_SELECTOR) != 2 * duty)
		goto fail;
	ret = regmap_update_bits(t->map, FLED_EN, TORCH_MASK, TORCH_EN | CHANNEL(i));
	if (!ret)
		ret = regmap_read(t->map, FLED_EN, &en);
	if (ret || (en & (TORCH_MASK | STROBE_EN)) != (TORCH_EN | CHANNEL(i)))
		goto fail;
	ret = torch_fault(t, i);
	if (ret)
		goto fail;
	t->expires = timeout ? (jiffies + msecs_to_jiffies(timeout) ?: 1) : 0;
	torch_schedule(t);
	return 0;
fail:
	torch_off(t);
	return ret ?: -EIO;
}

static int torch_led_set(struct led_classdev *led, enum led_brightness value)
{
	struct j10_led *l = container_of(led, struct j10_led, led);
	struct j10_torch *t = l->torch;
	int ret = 0;

	mutex_lock(&t->lock);
	if (!t->ready || t->suspended)
		ret = value ? -ENODEV : 0;
	else if (value)
		ret = torch_on(t, l->index, min_t(unsigned int, value, MAX_DUTY), 0, NULL);
	else if (t->active == l->index && !t->owner)
		ret = torch_off(t);
	mutex_unlock(&t->lock);
	return ret;
}

static enum led_brightness torch_led_get(struct led_classdev *led)
{
	struct j10_led *l = container_of(led, struct j10_led, led);
	struct j10_torch *t = l->torch;
	unsigned int en, sel, value = 0;

	mutex_lock(&t->lock);
	if (t->ready && !t->suspended && !regmap_read(t->map, FLED_EN, &en) &&
	    (en & (TORCH_EN | CHANNEL(l->index))) == (TORCH_EN | CHANNEL(l->index)) &&
	    !regmap_read(t->map, FLED_CURRENT(l->index), &sel))
		value = max_t(unsigned int, 1, (sel & FLED_SELECTOR) / 2);
	mutex_unlock(&t->lock);
	return value;
}

static int torch_open(struct inode *inode, struct file *file)
{
	struct j10_torch *t = container_of(file->private_data, struct j10_torch, misc);
	struct j10_session *s;

	s = kzalloc(sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;
	kref_get(&t->ref);
	s->torch = t;
	s->timeout[0] = s->timeout[1] = 600;
	file->private_data = s;
	return 0;
}

static int torch_release(struct inode *inode, struct file *file)
{
	struct j10_session *s = file->private_data;
	struct j10_torch *t = s->torch;
	int ret = 0;

	mutex_lock(&t->lock);
	if (t->ready && t->owner == file)
		ret = torch_off(t);
	mutex_unlock(&t->lock);
	kfree(s);
	kref_put(&t->ref, torch_free);
	return ret;
}

static long torch_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct j10_session *s = file->private_data;
	struct j10_torch *t = s->torch;
	struct flashlight_user_arg a;
	void __user *p = (void __user *)arg;
	int i, ret = 0;
	bool reply = false;

	if (copy_from_user(&a, p, sizeof(a)))
		return -EFAULT;
	if (a.type_id != 1 || a.ct_id < 1 || a.ct_id > 2)
		return -EINVAL;
	i = a.ct_id - 1;
	mutex_lock(&t->lock);
	if (!t->ready || t->suspended) {
		ret = -ENODEV;
		goto out;
	}
	switch (cmd) {
	case FLASH_IOC_GET_PROTOCOL_VERSION:
		ret = 2;
		break;
	case FLASH_IOC_GET_MAX_TORCH_DUTY:
		a.arg = MAX_DUTY;
		reply = true;
		break;
	case FLASH_IOC_GET_DUTY_NUMBER:
		a.arg = MAX_DUTY + 1;
		reply = true;
		break;
	case FLASH_IOC_GET_DUTY_CURRENT:
		if (a.arg < 0 || a.arg > MAX_DUTY) {
			ret = -EINVAL;
			break;
		}
		a.arg = 25 * (a.arg + 1);
		reply = true;
		break;
	case FLASH_IOC_IS_HARDWARE_READY:
	case FLASH_IOC_IS_CHARGER_READY:
		a.arg = !t->stopping && !torch_fault(t, i);
		reply = true;
		break;
	case FLASHLIGHTIOC_X_SET_DRIVER:
		if (!(file->f_mode & FMODE_WRITE))
			ret = -EBADF;
		else if (a.arg != 0 && a.arg != 1)
			ret = -EINVAL;
		else {
			s->enabled[i] = a.arg;
			if (!a.arg && t->owner == file && t->active == i)
				ret = torch_off(t);
		}
		break;
	case FLASH_IOC_SET_SCENARIO:
		if (a.arg != FLASHLIGHT_SCENARIO_FLASHLIGHT)
			ret = -EOPNOTSUPP;
		break;
	case FLASH_IOC_SET_TIME_OUT_TIME_MS:
		if (a.arg < 0 || a.arg > 600000)
			ret = -EINVAL;
		else
			s->timeout[i] = a.arg;
		break;
	case FLASH_IOC_SET_DUTY:
		if (a.arg < 0 || a.arg > MAX_DUTY)
			ret = -EINVAL;
		else
			s->duty[i] = a.arg;
		break;
	case FLASH_IOC_SET_ONOFF:
		if (!s->enabled[i])
			ret = -EACCES;
		else if (a.arg == 1)
			ret = torch_on(t, i, s->duty[i], s->timeout[i], file);
		else if (a.arg != 0)
			ret = -EINVAL;
		else if (t->active == i)
			ret = t->owner == file ? torch_off(t) : -EBUSY;
		break;
	default:
		ret = -ENOTTY;
	}
out:
	mutex_unlock(&t->lock);
	if (reply && copy_to_user(p, &a, sizeof(a)))
		return -EFAULT;
	return ret;
}

static const struct file_operations torch_fops = {
	.owner = THIS_MODULE,
	.open = torch_open,
	.release = torch_release,
	.unlocked_ioctl = torch_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static ssize_t torch_status_show(struct device *dev, struct device_attribute *attr,
				 char *buf)
{
	struct j10_torch *t = dev_get_drvdata(dev);
	unsigned int en, a, b, status, charger;
	int ret;

	mutex_lock(&t->lock);
	ret = !t->ready || t->suspended ? -ENODEV : regmap_read(t->map, FLED_EN, &en);
	if (!ret)
		ret = regmap_read(t->map, FLED_CURRENT(0), &a);
	if (!ret)
		ret = regmap_read(t->map, FLED_CURRENT(1), &b);
	if (!ret)
		ret = regmap_read(t->map, FLED_STAT, &status);
	if (!ret)
		ret = regmap_read(t->map, CHG_STAT, &charger);
	if (!ret)
		ret = sysfs_emit(buf, "en=%#x sel=%u,%u stat=%#x chg=%#x faults=%u\n",
				 en, (unsigned int)(a & FLED_SELECTOR),
				 (unsigned int)(b & FLED_SELECTOR), status, charger, t->faults);
	mutex_unlock(&t->lock);
	return ret;
}
static DEVICE_ATTR_RO(torch_status);

static int torch_probe(struct platform_device *pdev)
{
	static const char * const names[] = { "torch-light0", "torch-light1" };
	struct device *dev = &pdev->dev;
	struct platform_device *parent;
	struct device_node *np;
	struct j10_torch *t;
	unsigned int en;
	int i = 0, ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") || !dev->parent ||
	    !of_device_is_compatible(dev->parent->of_node, "mediatek,subpmic"))
		return -ENODEV;

	np = of_find_compatible_node(NULL, NULL, "mediatek,flashlights_mt6360");
	if (!np || !of_device_is_available(np)) {
		of_node_put(np);
		return -ENODEV;
	}
	parent = of_find_device_by_node(np);
	of_node_put(np);
	if (!parent)
		return -EPROBE_DEFER;
	t = kzalloc(sizeof(*t), GFP_KERNEL);
	if (!t) {
		put_device(&parent->dev);
		return -ENOMEM;
	}
	kref_init(&t->ref);
	mutex_init(&t->lock);
	INIT_DELAYED_WORK(&t->watch, torch_watch);
	t->active = -1;
	t->map = dev_get_regmap(dev->parent, NULL);
	if (!t->map) {
		ret = -ENODEV;
		goto fail;
	}
	ret = regmap_read(t->map, FLED_EN, &en);
	if (ret)
		goto fail;
	if (en & (STROBE_EN | TORCH_MASK)) {
		ret = -EBUSY;
		goto fail;
	}

	platform_set_drvdata(pdev, t);
	for (i = 0; i < ARRAY_SIZE(names); i++) {
		struct j10_led *l = &t->leds[i];

		l->torch = t;
		l->index = i;
		l->led.name = names[i];
		l->led.max_brightness = 2047;
		l->led.flags = LED_REJECT_NAME_CONFLICT;
		l->led.brightness_get = torch_led_get;
		l->led.brightness_set_blocking = torch_led_set;
		ret = led_classdev_register(&parent->dev, &l->led);
		if (ret)
			goto fail;
	}

	ret = device_create_file(dev, &dev_attr_torch_status);
	if (ret)
		goto fail;
	t->misc.minor = MISC_DYNAMIC_MINOR;
	t->misc.name = "flashlight";
	t->misc.parent = dev;
	t->misc.fops = &torch_fops;
	ret = misc_register(&t->misc);
	if (ret) {
		device_remove_file(dev, &dev_attr_torch_status);
		goto fail;
	}
	mutex_lock(&t->lock);
	t->ready = true;
	mutex_unlock(&t->lock);
	put_device(&parent->dev);
	dev_info(dev, "J10 torch ready, one channel at a time, 100 mA maximum\n");
	return 0;
fail:
	while (i > 0)
		led_classdev_unregister(&t->leds[--i].led);
	put_device(&parent->dev);
	kref_put(&t->ref, torch_free);
	return dev_err_probe(dev, ret, "J10 torch registration failed\n");
}

static void torch_shutdown(struct platform_device *pdev)
{
	struct j10_torch *t = platform_get_drvdata(pdev);
	int retry;

	mutex_lock(&t->lock);
	t->ready = false;
	/* Retry transient bus failures before detaching the work item. */
	for (retry = 0; retry < 10 && torch_off(t); retry++)
		usleep_range(5000, 6000);
	if (t->active >= 0)
		dev_err(&pdev->dev, "unable to confirm torch shutdown\n");
	mutex_unlock(&t->lock);
	cancel_delayed_work_sync(&t->watch);
}

static void torch_remove(struct platform_device *pdev)
{
	struct j10_torch *t = platform_get_drvdata(pdev);

	misc_deregister(&t->misc);
	device_remove_file(&pdev->dev, &dev_attr_torch_status);
	torch_shutdown(pdev);
	led_classdev_unregister(&t->leds[1].led);
	led_classdev_unregister(&t->leds[0].led);
	kref_put(&t->ref, torch_free);
}

static int torch_suspend(struct device *dev)
{
	struct j10_torch *t = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&t->lock);
	ret = torch_off(t);
	t->suspended = !ret;
	mutex_unlock(&t->lock);
	return ret;
}

static int torch_resume(struct device *dev)
{
	struct j10_torch *t = dev_get_drvdata(dev);

	mutex_lock(&t->lock);
	t->suspended = false;
	mutex_unlock(&t->lock);
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(torch_pm, torch_suspend, torch_resume);

static struct platform_driver torch_driver = {
	.probe = torch_probe,
	.remove = torch_remove,
	.shutdown = torch_shutdown,
	.driver = {
		.name = "mt6360-led",
		.suppress_bind_attrs = true,
		.pm = pm_sleep_ptr(&torch_pm),
	},
};
module_platform_driver(torch_driver);
MODULE_DESCRIPTION("Xiaomi J10 MT6360 torch");
MODULE_LICENSE("GPL");
