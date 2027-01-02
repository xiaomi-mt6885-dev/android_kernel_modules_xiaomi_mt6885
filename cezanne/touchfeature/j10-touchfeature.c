// SPDX-License-Identifier: GPL-2.0-only
/* J10 Xiaomi TouchFeature ABI. The GT9896 driver owns all controller access. */
#include <linux/compat.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "api.h"
#include "modes.h"

struct j10_touch {
	struct miscdevice misc;
	struct class *class;
	struct device *panel;
	struct kref ref;
	struct mutex lock;
	bool gone;
};

static void drop_ref(struct kref *ref)
{
	kfree(container_of(ref, struct j10_touch, ref));
}

static int feature_open(struct inode *inode, struct file *file)
{
	struct j10_touch *touch = container_of(file->private_data, struct j10_touch, misc);

	kref_get(&touch->ref);
	file->private_data = touch;
	return 0;
}

static int feature_close(struct inode *inode, struct file *file)
{
	struct j10_touch *touch = file->private_data;

	kref_put(&touch->ref, drop_ref);
	return 0;
}

static long feature_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct j10_touch *touch = file->private_data;
	void __user *ptr = (void __user *)arg;
	int words[6];
	int ret;

	/* 4.14 uses _IOC_NR and a fixed six-int payload on both ABIs. */
	if (_IOC_NR(cmd) > J10_RESET)
		return -ENOTTY;
	if (copy_from_user(words, ptr, sizeof(words)))
		return -EFAULT;
	mutex_lock(&touch->lock);
	ret = touch->gone ? -ENODEV : j10_gt9896_feature(_IOC_NR(cmd), words);
	mutex_unlock(&touch->lock);
	if (ret)
		return ret;
	return copy_to_user(ptr, words, sizeof(words)) ? -EFAULT : 0;
}

static void feature_detach(struct j10_touch *touch)
{
	int words[6] = { J10_FOD };

	mutex_lock(&touch->lock);
	touch->gone = true;
	j10_gt9896_feature(J10_RESET, words);
	mutex_unlock(&touch->lock);
}

static const struct file_operations feature_ops = {
	.owner = THIS_MODULE,
	.open = feature_open,
	.release = feature_close,
	.unlocked_ioctl = feature_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl = compat_ptr_ioctl,
#endif
};

static ssize_t touch_vendor_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int words[6] = {};
	int ret = j10_gt9896_feature(J10_CURRENT, words);

	/* goodix_touch_vendor_read() returns '2' on this board. */
	return ret ? ret : sysfs_emit(buf, "2\n");
}
static DEVICE_ATTR_RO(touch_vendor);
static struct attribute *panel_attrs[] = { &dev_attr_touch_vendor.attr, NULL };
ATTRIBUTE_GROUPS(panel);

static int feature_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct j10_touch *touch;
	const char *name;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885") ||
	    of_property_read_string(dev->of_node, "touch,name", &name) ||
	    strcmp(name, "xiaomi-touch"))
		return -ENODEV;
	touch = kzalloc(sizeof(*touch), GFP_KERNEL);
	if (!touch)
		return -ENOMEM;
	kref_init(&touch->ref);
	mutex_init(&touch->lock);
	touch->class = class_create("touch");
	if (IS_ERR(touch->class)) {
		ret = PTR_ERR(touch->class);
		goto free;
	}
	touch->panel = device_create_with_groups(touch->class, NULL, 0, NULL,
						  panel_groups, "touch_dev");
	if (IS_ERR(touch->panel)) {
		ret = PTR_ERR(touch->panel);
		goto drop_class;
	}
	touch->misc.minor = MISC_DYNAMIC_MINOR;
	touch->misc.name = "xiaomi-touch";
	touch->misc.fops = &feature_ops;
	ret = misc_register(&touch->misc);
	if (ret)
		goto drop_panel;
	platform_set_drvdata(pdev, touch);
	return 0;

drop_panel:
	device_unregister(touch->panel);
drop_class:
	class_destroy(touch->class);
free:
	kref_put(&touch->ref, drop_ref);
	return ret;
}

static void feature_remove(struct platform_device *pdev)
{
	struct j10_touch *touch = platform_get_drvdata(pdev);

	misc_deregister(&touch->misc);
	feature_detach(touch);
	device_unregister(touch->panel);
	class_destroy(touch->class);
	kref_put(&touch->ref, drop_ref);
}

static const struct of_device_id feature_ids[] = {
	{ .compatible = "xiaomi-touch" }, {}
};
MODULE_DEVICE_TABLE(of, feature_ids);
static struct platform_driver feature_driver = {
	.driver = { .name = "xiaomi-touch", .of_match_table = feature_ids },
	.probe = feature_probe,
	.remove = feature_remove,
};
module_platform_driver(feature_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Xiaomi Cezanne GT9896 TouchFeature controls");
