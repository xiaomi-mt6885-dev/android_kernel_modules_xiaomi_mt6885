// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne NXP I2C NCI transport. ABI from stock drivers/nfc/pn553.h. */
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/gpio.h>
#include <linux/gpio/consumer.h>
#include <linux/of_gpio.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "pn553.h"

#define NQ_MAX 512

struct nq_dev {
	struct miscdevice misc;
	struct kref refs;
	struct i2c_client *client;
	struct gpio_desc *irq, *ven, *firm;
	struct mutex io, reader;
	wait_queue_head_t wq;
	atomic_t armed;
	bool gone, powered, wake;
};

static void nq_free(struct kref *ref)
{
	kfree(container_of(ref, struct nq_dev, refs));
}

static int nq_open(struct inode *ino, struct file *fp)
{
	struct nq_dev *nq = container_of(fp->private_data, struct nq_dev, misc);

	kref_get(&nq->refs);
	fp->private_data = nq;
	return 0;
}

static int nq_release(struct inode *ino, struct file *fp)
{
	struct nq_dev *nq = fp->private_data;

	kref_put(&nq->refs, nq_free);
	return 0;
}

static void nq_disarm(struct nq_dev *nq)
{
	if (atomic_xchg(&nq->armed, 0))
		disable_irq_nosync(nq->client->irq);
}

static irqreturn_t nq_irq(int irq, void *arg)
{
	struct nq_dev *nq = arg;

	nq_disarm(nq);
	pm_wakeup_event(&nq->client->dev, 2000);
	wake_up_interruptible(&nq->wq);
	return IRQ_HANDLED;
}

static ssize_t nq_read(struct file *fp, char __user *buf, size_t count,
		       loff_t *pos)
{
	struct nq_dev *nq = fp->private_data;
	u8 tmp[NQ_MAX];
	int ret;

	if (!count)
		return 0;
	count = min(count, sizeof(tmp));
	if (mutex_lock_interruptible(&nq->reader))
		return -ERESTARTSYS;
	mutex_lock(&nq->io);
	for (;;) {
		if (nq->gone || !nq->powered) {
			ret = nq->gone ? -ENODEV : -EHOSTDOWN;
			goto out;
		}
		ret = gpiod_get_value_cansleep(nq->irq);
		if (ret < 0)
			goto out;
		if (ret)
			break;
		if (fp->f_flags & O_NONBLOCK) {
			ret = -EAGAIN;
			goto out;
		}
		atomic_set(&nq->armed, 1);
		enable_irq(nq->client->irq);
		mutex_unlock(&nq->io);
		ret = wait_event_interruptible(nq->wq, !atomic_read(&nq->armed));
		mutex_lock(&nq->io);
		nq_disarm(nq);
		if (ret)
			goto out;
	}
	ret = i2c_master_recv(nq->client, tmp, count);
	usleep_range(1000, 1200);
out:
	mutex_unlock(&nq->io);
	mutex_unlock(&nq->reader);
	if (ret > 0 && (size_t)ret > count)
		return -EIO;
	if (ret > 0 && copy_to_user(buf, tmp, ret))
		return -EFAULT;
	return ret;
}

static ssize_t nq_write(struct file *fp, const char __user *buf, size_t count,
			loff_t *pos)
{
	struct nq_dev *nq = fp->private_data;
	u8 tmp[NQ_MAX];
	int ret;

	if (!count)
		return 0;
	if (count > sizeof(tmp))
		return -EMSGSIZE;
	if (copy_from_user(tmp, buf, count))
		return -EFAULT;
	mutex_lock(&nq->io);
	if (nq->gone || !nq->powered)
		ret = nq->gone ? -ENODEV : -EHOSTDOWN;
	else {
		ret = i2c_master_send(nq->client, tmp, count);
		usleep_range(1000, 1200);
		if (ret >= 0 && ret != count)
			ret = -EIO;
	}
	mutex_unlock(&nq->io);
	return ret;
}

static void nq_off(struct nq_dev *nq)
{
	nq->powered = false;
	nq_disarm(nq);
	wake_up_interruptible(&nq->wq);
	gpiod_set_value_cansleep(nq->firm, 0);
	gpiod_set_value_cansleep(nq->ven, 0);
}

/* Keep firmware provisioning and eSE arbitration outside this NCI-only port.
 * Never acknowledge an unimplemented secure-element transaction.
 */
static long nq_ioctl(struct file *fp, unsigned int cmd, unsigned long arg)
{
	struct nq_dev *nq = fp->private_data;
	int ret = 0;

	if (cmd != PN544_SET_PWR)
		return -ENOTTY;
	mutex_lock(&nq->io);
	if (nq->gone) {
		ret = -ENODEV;
		goto out;
	}
	switch (arg) {
	case 0:
		nq_off(nq);
		break;
	case 5:
		nq_off(nq);
		msleep(10);
		fallthrough;
	case 1:
		gpiod_set_value_cansleep(nq->firm, 0);
		gpiod_set_value_cansleep(nq->ven, 1);
		msleep(10);
		nq->powered = true;
		break;
	case 6:
		gpiod_set_value_cansleep(nq->firm, 0);
		break;
	default:
		ret = -EOPNOTSUPP;
	}
out:
	mutex_unlock(&nq->io);
	return ret;
}

static const struct file_operations nq_ops = {
	.owner = THIS_MODULE,
	.open = nq_open,
	.release = nq_release,
	.read = nq_read,
	.write = nq_write,
	.unlocked_ioctl = nq_ioctl,
	.compat_ioctl = nq_ioctl,
};

/* Stock DTBO exposes qcom,nq-* names without the -gpios suffix. */
static struct gpio_desc *nq_gpio(struct device *dev, const char *name,
				 const char *stock, bool input)
{
	struct gpio_desc *desc;
	int pin, ret;

	desc = devm_gpiod_get_optional(dev, name, input ? GPIOD_IN : GPIOD_OUT_LOW);
	if (desc)
		return desc;
	pin = of_get_named_gpio(dev->of_node, stock, 0);
	if (pin < 0)
		return ERR_PTR(pin);
	ret = devm_gpio_request_one(dev, pin, input ? GPIOF_IN : GPIOF_OUT_INIT_LOW, stock);
	if (ret)
		return ERR_PTR(ret);
	desc = gpio_to_desc(pin);
	return desc ?: ERR_PTR(-ENODEV);
}

static int nq_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct nq_dev *nq;
	int ret, irq;

	if (!of_machine_is_compatible("xiaomi,cezanne") || client->addr != 0x28 ||
	    client->adapter->nr != 6)
		return -ENODEV;
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -EOPNOTSUPP;
	nq = kzalloc(sizeof(*nq), GFP_KERNEL);
	if (!nq)
		return -ENOMEM;
	kref_init(&nq->refs);
	mutex_init(&nq->io);
	mutex_init(&nq->reader);
	init_waitqueue_head(&nq->wq);
	nq->client = client;
	nq->irq = nq_gpio(dev, "irq", "qcom,nq-irq", true);
	ret = PTR_ERR_OR_ZERO(nq->irq);
	if (ret)
		goto free;
	irq = gpiod_to_irq(nq->irq);
	if (irq <= 0 || (client->irq && irq != client->irq)) {
		ret = irq < 0 ? irq : -EINVAL;
		goto free;
	}
	client->irq = irq;
	nq->firm = nq_gpio(dev, "firm", "qcom,nq-firm", false);
	ret = PTR_ERR_OR_ZERO(nq->firm);
	if (ret)
		goto free;
	nq->ven = nq_gpio(dev, "ven", "qcom,nq-ven", false);
	ret = PTR_ERR_OR_ZERO(nq->ven);
	if (ret)
		goto free;
	ret = request_irq(irq, nq_irq, IRQF_TRIGGER_HIGH | IRQF_NO_AUTOEN,
			  "nq-nci", nq);
	if (ret)
		goto free;
	ret = device_init_wakeup(dev, true);
	if (ret)
		goto irq_free;
	nq->misc.minor = MISC_DYNAMIC_MINOR;
	nq->misc.name = "nq-nci";
	nq->misc.fops = &nq_ops;
	nq->misc.parent = dev;
	i2c_set_clientdata(client, nq);
	ret = misc_register(&nq->misc);
	if (!ret)
		return 0;
	device_init_wakeup(dev, false);
irq_free:
	free_irq(irq, nq);
free:
	kfree(nq);
	return ret;
}

static void nq_remove(struct i2c_client *client)
{
	struct nq_dev *nq = i2c_get_clientdata(client);

	misc_deregister(&nq->misc);
	mutex_lock(&nq->io);
	nq->gone = true;
	nq_off(nq);
	if (nq->wake)
		disable_irq_wake(client->irq);
	mutex_unlock(&nq->io);
	free_irq(client->irq, nq);
	device_init_wakeup(&client->dev, false);
	kref_put(&nq->refs, nq_free);
}

static int nq_suspend(struct device *dev)
{
	struct nq_dev *nq = dev_get_drvdata(dev);
	int ret = 0;

	mutex_lock(&nq->io);
	if (device_may_wakeup(dev) && atomic_read(&nq->armed)) {
		ret = enable_irq_wake(nq->client->irq);
		nq->wake = !ret;
	}
	mutex_unlock(&nq->io);
	return ret;
}

static int nq_resume(struct device *dev)
{
	struct nq_dev *nq = dev_get_drvdata(dev);
	int ret = 0;

	mutex_lock(&nq->io);
	if (nq->wake) {
		ret = disable_irq_wake(nq->client->irq);
		nq->wake = false;
	}
	mutex_unlock(&nq->io);
	return ret;
}
static DEFINE_SIMPLE_DEV_PM_OPS(nq_pm, nq_suspend, nq_resume);
static const struct of_device_id of_ids[] = {
	{ .compatible = "xiaomi,cezanne-nq-nci" },
	{ .compatible = "qcom,nq-nci" }, {}
};
MODULE_DEVICE_TABLE(of, of_ids);
static struct i2c_driver nq_driver = {
	.driver = { .name = "j10-nq-nci", .of_match_table = of_ids,
		    .pm = pm_sleep_ptr(&nq_pm) },
	.probe = nq_probe,
	.remove = nq_remove,
};
module_i2c_driver(nq_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne NXP NFC controller I2C transport");
