// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne secondary camera identification on an existing 24 MHz handoff.
 * No GPIO, sensor, EEPROM, clock or supply configuration writes.
 */
#include <linux/capability.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "aux.h"

struct aux_bus {
	struct i2c_adapter *adapter;
	void __iomem *gpio, *top, *pll;
};

static DEFINE_MUTEX(aux_lock);

static int aux_byte(struct aux_bus *bus, unsigned int addr, unsigned int reg,
		    unsigned int len, unsigned char *value)
{
	u8 buf[] = { reg >> 8, reg & 0xff };
	struct i2c_msg messages[] = {
		{ .addr = addr, .len = len, .buf = buf + 2 - len },
		{ .addr = addr, .flags = I2C_M_RD, .len = 1, .buf = value },
	};
	int ret = __i2c_transfer(bus->adapter, messages, 2);

	return ret == 2 ? 0 : ret < 0 ? ret : -EIO;
}

static void aux_wait(void)
{
	usleep_range(5000, 5300);
}

static unsigned int pin_mode(struct aux_bus *b, unsigned int pin)
{
	return (readl(b->gpio + 0x300 + pin / 8 * 0x10) >> (4 * (pin % 8))) & 0xf;
}

static bool handoff_ok(struct aux_bus *b, const struct aux_route *r)
{
	u32 scl = r->bus == 4 ? 139 : 122;
	u32 bit = BIT(r->rst - 128);

	return pin_mode(b, scl) == 1 && pin_mode(b, scl + 1) == 1 &&
	       pin_mode(b, r->mclk) == 1 && !pin_mode(b, r->rst) &&
	       (readl(b->gpio + 0x040) & bit) && (readl(b->gpio + 0x140) & bit) &&
	       ((readl(b->top + r->tg_reg) >> r->shift) & 0x87) == 1 &&
	       (readl(b->pll + 0x308) & 0x800001) == 0x800001 &&
	       (readl(b->pll + 0x30c) & 0x073fffff) == (96 << 14) &&
	       (readl(b->pll + 0x314) & 3) == 1;
}

static void __iomem *map_checked(const char *path, u32 addr, u32 size)
{
	struct device_node *np = of_find_node_by_path(path);
	void __iomem *base = NULL;
	struct resource res;

	if (np && of_device_is_available(np) && !of_address_to_resource(np, 0, &res) &&
	    res.start == addr && resource_size(&res) == size)
		base = of_iomap(np, 0);
	of_node_put(np);
	return base;
}

static int identify(unsigned int slot)
{
	const struct aux_route *r = &routes[slot];
	struct device_node *np, *parent;
	struct i2c_client *client, *cal = NULL;
	struct aux_bus bus = {};
	char key[32];
	const char *name;
	int ret = -ENODEV;

	np = of_find_node_by_path("/kd_camera_hw1@1a004000");
	snprintf(key, sizeof(key), "cam%u_enable_sensor", slot);
	if (!np || !of_device_is_available(np) ||
	    of_property_read_string(np, key, &name) || strcmp(name, aux_table[slot].name)) {
		of_node_put(np);
		return -ENODEV;
	}
	of_node_put(np);
	np = of_find_node_by_path(r->node);
	parent = np ? of_get_parent(np) : NULL;
	if (parent && of_device_is_available(np) &&
	    of_device_is_compatible(parent, "mediatek,mt6873-i2c"))
		bus.adapter = of_get_i2c_adapter_by_node(parent);
	of_node_put(parent);
	of_node_put(np);
	if (!bus.adapter)
		return -ENODEV;
	if (bus.adapter->nr != r->bus || !i2c_check_functionality(bus.adapter, I2C_FUNC_I2C))
		goto out;
	bus.gpio = map_checked("/gpio@10005000", 0x10005000, 0x1000);
	bus.top = map_checked("/topckgen@10000000", 0x10000000, 0x1000);
	bus.pll = map_checked("/apmixed@1000c000", 0x1000c000, 0xe00);
	if (!bus.gpio || !bus.top || !bus.pll)
		goto out;
	ret = -EHOSTDOWN;
	if (!handoff_ok(&bus, r))
		goto out;
	if (slot == 1) {
		np = of_find_node_by_path("/i2c4@11D02000/camera_eeprom1@54");
		if (np)
			cal = of_find_i2c_device_by_node(np);
		of_node_put(np);
		ret = -ENODEV;
		if (!cal || cal->adapter != bus.adapter || cal->addr != 0x54)
			goto out;
	}
	client = i2c_new_dummy_device(bus.adapter, r->addr);
	if (IS_ERR(client)) {
		ret = PTR_ERR(client);
		goto out;
	}
	ret = -EBUSY;
	if (i2c_trylock_bus(bus.adapter, I2C_LOCK_ROOT_ADAPTER)) {
		ret = handoff_ok(&bus, r) ? read_id(&bus, slot) : -EHOSTDOWN;
		if (!ret && !handoff_ok(&bus, r))
			ret = -EHOSTDOWN;
		i2c_unlock_bus(bus.adapter, I2C_LOCK_ROOT_ADAPTER);
	}
	i2c_unregister_device(client);
out:
	if (cal)
		put_device(&cal->dev);
	if (bus.gpio)
		iounmap(bus.gpio);
	if (bus.top)
		iounmap(bus.top);
	if (bus.pll)
		iounmap(bus.pll);
	i2c_put_adapter(bus.adapter);
	return ret;
}

static int aux_open(struct inode *inode, struct file *file)
{
	struct aux_session *session;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	session = kzalloc(sizeof(*session), GFP_KERNEL);
	if (!session)
		return -ENOMEM;
	file->private_data = session;
	return nonseekable_open(inode, file);
}

static int aux_release(struct inode *inode, struct file *file)
{
	kfree(file->private_data);
	return 0;
}

static long aux_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct aux_session *session = file->private_data;
	void __user *ptr = (void __user *)arg;
	struct j10_request q;
	unsigned int id;
	u32 len;
	int ret = 0;
	bool select;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (cmd != J10_FEATURE && cmd != J10_GETINFO2)
		return -ENOTTY;
	if (copy_from_user(&q, ptr, sizeof(q)))
		return -EFAULT;
	if (!q.index || q.index >= ARRAY_SIZE(routes))
		return -ENODEV;
	select = cmd == J10_FEATURE && q.feature == J10_SET_DRIVER;
	if (select) {
		if (!q.payload || !access_ok(u64_to_user_ptr(q.payload), sizeof(struct j10_driver_info)) ||
		    copy_from_user(&len, u64_to_user_ptr(q.aux), sizeof(len)))
			return -EFAULT;
		if (len != sizeof(struct j10_driver_info))
			return -EINVAL;
	}
	mutex_lock(&aux_lock);
	if (select)
		ret = aux_select(session, q.index);
	id = session->measured;
	mutex_unlock(&aux_lock);
	return ret ?: aux_query(cmd, &q, id);
}

static const struct file_operations aux_ops = {
	.owner = THIS_MODULE,
	.open = aux_open,
	.release = aux_release,
	.unlocked_ioctl = aux_ioctl,
};
static struct miscdevice aux_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "j10-aux-camera",
	.mode = 0600,
	.fops = &aux_ops,
};

static int __init aux_init(void)
{
	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	return misc_register(&aux_dev);
}
module_init(aux_init);

static void __exit aux_exit(void)
{
	misc_deregister(&aux_dev);
}
module_exit(aux_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("J10 auxiliary sensors, pre-powered read-only ID and descriptors");
