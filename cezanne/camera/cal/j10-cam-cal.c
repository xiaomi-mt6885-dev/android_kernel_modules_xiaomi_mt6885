// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne CAM_CAL v2. No EEPROM programming or camera power ownership. */
#include <linux/compat.h>
#include <linux/fs.h>
#include <linux/i2c.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "cal.h"

struct j10_cal {
	struct miscdevice misc;
	struct kref ref;
	struct mutex lock;
	struct i2c_client *client;
	const struct j10_route *route;
};

static void cal_free(struct kref *ref)
{
	kfree(container_of(ref, struct j10_cal, ref));
}

static int cal_open(struct inode *inode, struct file *file)
{
	struct j10_cal *cal = container_of(file->private_data, struct j10_cal, misc);

	/* misc_open holds misc_mtx until this callback returns. */
	kref_get(&cal->ref);
	file->private_data = cal;
	return 0;
}

static int cal_release(struct inode *inode, struct file *file)
{
	struct j10_cal *cal = file->private_data;

	kref_put(&cal->ref, cal_free);
	return 0;
}

static loff_t cal_seek(struct file *file, loff_t pos, int whence)
{
	return fixed_size_llseek(file, pos, whence, J10_CAL_SIZE);
}

static ssize_t cal_read(struct file *file, char __user *dst, size_t len, loff_t *pos)
{
	struct j10_cal *cal = file->private_data;
	u8 *buf;
	int ret;

	if (*pos < 0 || *pos > J10_CAL_SIZE)
		return -EINVAL;
	if (!len || *pos == J10_CAL_SIZE)
		return 0;
	len = min_t(size_t, len, J10_CAL_SIZE - *pos);
	buf = kmalloc(len, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;

	mutex_lock(&cal->lock);
	ret = cal->client ? j10_read_region(cal->client, *pos, len, buf) : -ENODEV;
	mutex_unlock(&cal->lock);

	if (!ret && copy_to_user(dst, buf, len))
		ret = -EFAULT;
	kfree(buf);
	if (ret)
		return ret;
	*pos += len;
	return len;
}

static long cal_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct j10_cal *cal = file->private_data;
	u32 sensor;

	if (cmd != J10_SENSOR_INFO)
		return -ENOTTY;
	if (copy_from_user(&sensor, (void __user *)arg, sizeof(sensor)))
		return -EFAULT;
	/* Each EEPROM has a dedicated DT client. Never retarget an address. */
	if (sensor && sensor != cal->route->id)
		return -ENODEV;
	return READ_ONCE(cal->client) ? 0 : -ENODEV;
}

static const struct file_operations cal_ops = {
	.owner = THIS_MODULE,
	.open = cal_open,
	.release = cal_release,
	.llseek = cal_seek,
	.read = cal_read,
	.unlocked_ioctl = cal_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static int cal_probe(struct i2c_client *client)
{
	const struct j10_route *route;
	struct j10_cal *cal;
	int ret;

	if (!of_device_is_compatible(of_root, "xiaomi,cezanne") ||
	    !of_device_is_compatible(of_root, "mediatek,mt6885") ||
	    !client->dev.of_node || (client->flags & I2C_CLIENT_TEN))
		return -ENODEV;
	route = j10_find(i2c_adapter_id(client->adapter), client->addr);
	if (!route || !of_node_name_eq(client->dev.of_node, route->name))
		return -ENODEV;
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -EOPNOTSUPP;
	cal = kzalloc(sizeof(*cal), GFP_KERNEL);
	if (!cal)
		return -ENOMEM;

	kref_init(&cal->ref);
	mutex_init(&cal->lock);
	cal->client = client;
	cal->route = route;
	cal->misc = (struct miscdevice) {
		.minor = MISC_DYNAMIC_MINOR,
		.name = route->name,
		.parent = &client->dev,
		.fops = &cal_ops,
		.mode = 0400,
	};
	ret = misc_register(&cal->misc);
	if (ret) {
		kref_put(&cal->ref, cal_free);
		return ret;
	}
	i2c_set_clientdata(client, cal);
	return 0;
}

static void cal_remove(struct i2c_client *client)
{
	struct j10_cal *cal = i2c_get_clientdata(client);

	misc_deregister(&cal->misc);
	mutex_lock(&cal->lock);
	WRITE_ONCE(cal->client, NULL);
	mutex_unlock(&cal->lock);
	kref_put(&cal->ref, cal_free);
}

static const struct of_device_id j10_cal_ids[] = {
	{ .compatible = "mediatek,camera_eeprom" },
	{}
};
MODULE_DEVICE_TABLE(of, j10_cal_ids);

static struct i2c_driver j10_cal_driver = {
	.driver = {
		.name = "j10-cam-cal",
		.of_match_table = j10_cal_ids,
	},
	.probe = cal_probe,
	.remove = cal_remove,
};
module_i2c_driver(j10_cal_driver);
MODULE_DESCRIPTION("Cezanne MT6885 CAM_CAL v2 read-only camera EEPROMs");
MODULE_LICENSE("GPL");
