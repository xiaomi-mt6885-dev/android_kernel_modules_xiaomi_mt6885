// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne legacy Android IR HAL. See 4.14 drivers/misc/mediatek/irtx. */
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/pinctrl/consumer.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "j10-pulse.h"
#include "j10-pwm.h"

#define SET_CARRIER	_IOW('R', 0, unsigned int)
#define GET_SOLUTION	_IOR('R', 1, unsigned int)
#define SET_DUTY	_IOW('R', 2, unsigned int)
#define SET_LED		_IOW('R', 10, unsigned int)

struct j10_ir {
	struct miscdevice misc;
	struct mutex lock;
	struct kref refs;
	struct pwm_device *pwm;
	struct pinctrl *pins;
	struct pinctrl_state *idle, *send;
	u32 hz, duty, cycle;
	bool opened, gone;
};

static void ir_free(struct kref *refs)
{
	kfree(container_of(refs, struct j10_ir, refs));
}

static int ir_open(struct inode *ino, struct file *file)
{
	struct j10_ir *ir = container_of(file->private_data, struct j10_ir, misc);
	int ret = 0;

	mutex_lock(&ir->lock);
	if (ir->opened)
		ret = -EBUSY;
	else {
		ir->opened = true;
		kref_get(&ir->refs);
		file->private_data = ir;
	}
	mutex_unlock(&ir->lock);
	return ret;
}

static int ir_release(struct inode *ino, struct file *file)
{
	struct j10_ir *ir = file->private_data;

	mutex_lock(&ir->lock);
	ir->opened = false;
	if (!ir->gone)
		pinctrl_select_state(ir->pins, ir->idle);
	mutex_unlock(&ir->lock);
	kref_put(&ir->refs, ir_free);
	return 0;
}

static long ir_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct j10_ir *ir = file->private_data;
	u32 val, ticks, us;
	int ret;

	if (cmd == GET_SOLUTION)
		return put_user(1U, (u32 __user *)arg);
	if (cmd != SET_CARRIER && cmd != SET_DUTY && cmd != SET_LED)
		return -ENOTTY;
	if (get_user(val, (u32 __user *)arg))
		return -EFAULT;
	mutex_lock(&ir->lock);
	if (ir->gone)
		ret = -ENODEV;
	else if (cmd == SET_LED)
		ret = pinctrl_select_state(ir->pins, (val & 0xf) ? ir->send : ir->idle);
	else if (cmd == SET_CARRIER) {
		ret = j10_timing(8, val, ir->duty, ir->cycle, &ticks, &us);
		if (!ret)
			ir->hz = val;
	} else {
		ret = j10_timing(8, ir->hz, val >> 16, val & 0xffff, &ticks, &us);
		if (!ret) {
			ir->duty = val >> 16;
			ir->cycle = val & 0xffff;
		}
	}
	mutex_unlock(&ir->lock);
	return ret;
}

static ssize_t ir_write(struct file *file, const char __user *buf,
			size_t count, loff_t *pos)
{
	struct j10_ir *ir = file->private_data;
	struct device *dev;
	dma_addr_t dma;
	void *data;
	u32 ticks, us;
	int ret, idle;

	if (!count)
		return 0;
	mutex_lock(&ir->lock);
	if (ir->gone) {
		ret = -ENODEV;
		goto out;
	}
	ret = j10_timing(count, ir->hz, ir->duty, ir->cycle, &ticks, &us);
	if (ret)
		goto out;
	dev = ir->misc.parent;
	data = dma_alloc_coherent(dev, count - 4, &dma, GFP_KERNEL);
	if (!data) {
		ret = -ENOMEM;
		goto out;
	}
	if (copy_from_user(data, buf, count - 4)) {
		ret = -EFAULT;
		goto free;
	}
	ret = pinctrl_select_state(ir->pins, ir->send);
	if (!ret)
		ret = j10_pwm_ir(ir->pwm, dma, count / 4 - 1, ticks, us);
	idle = pinctrl_select_state(ir->pins, ir->idle);
	if (!ret)
		ret = idle;
free:
	dma_free_coherent(dev, count - 4, data, dma);
out:
	mutex_unlock(&ir->lock);
	return ret ? ret : (ssize_t)count;
}

static const struct file_operations ir_fops = {
	.owner = THIS_MODULE,
	.open = ir_open,
	.release = ir_release,
	.write = ir_write,
	.unlocked_ioctl = ir_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static int ir_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct j10_ir *ir;
	u32 ch, invert;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    of_property_read_u32(dev->of_node, "pwm_ch", &ch) || ch ||
	    of_property_read_u32(dev->of_node, "pwm_data_invert", &invert) || invert)
		return -ENODEV;
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	ir = kzalloc(sizeof(*ir), GFP_KERNEL);
	if (!ir)
		return -ENOMEM;
	ir->pwm = devm_pwm_get(dev, NULL);
	ret = PTR_ERR_OR_ZERO(ir->pwm);
	if (ret)
		goto fail;
	ir->pins = devm_pinctrl_get(dev);
	ret = PTR_ERR_OR_ZERO(ir->pins);
	if (ret)
		goto fail;
	ir->send = pinctrl_lookup_state(ir->pins, "irtx_gpio_led_set");
	ir->idle = pinctrl_lookup_state(ir->pins, "irtx_gpio_led_default");
	ret = PTR_ERR_OR_ZERO(ir->send) ?: PTR_ERR_OR_ZERO(ir->idle);
	if (ret)
		goto fail;
	ret = pinctrl_select_state(ir->pins, ir->idle);
	if (ret)
		goto fail;
	mutex_init(&ir->lock);
	kref_init(&ir->refs);
	ir->hz = 38009;
	ir->duty = 1;
	ir->cycle = 3;
	ir->misc.name = "irtx";
	ir->misc.minor = MISC_DYNAMIC_MINOR;
	ir->misc.parent = dev;
	ir->misc.fops = &ir_fops;
	platform_set_drvdata(pdev, ir);
	ret = misc_register(&ir->misc);
	if (!ret)
		return 0;
fail:
	kfree(ir);
	return ret;
}

static void ir_remove(struct platform_device *pdev)
{
	struct j10_ir *ir = platform_get_drvdata(pdev);

	misc_deregister(&ir->misc);
	mutex_lock(&ir->lock);
	ir->gone = true;
	pinctrl_select_state(ir->pins, ir->idle);
	mutex_unlock(&ir->lock);
	kref_put(&ir->refs, ir_free);
}

static const struct of_device_id matches[] = {
	{ .compatible = "xiaomi,cezanne-irtx" }, {}
};
MODULE_DEVICE_TABLE(of, matches);
static struct platform_driver ir_driver = {
	.driver = { .name = "j10-irtx", .of_match_table = matches },
	.probe = ir_probe,
	.remove = ir_remove,
};
module_platform_driver(ir_driver);
MODULE_IMPORT_NS("PWM");
MODULE_DESCRIPTION("Cezanne PWM infrared transmitter");
MODULE_LICENSE("GPL");
