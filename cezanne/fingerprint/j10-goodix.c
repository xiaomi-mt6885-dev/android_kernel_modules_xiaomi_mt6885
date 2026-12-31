// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cezanne GF3658 control interface. The only SPI read here is the G6 ID.
 * Sensor matching and all other sensor transactions belong to the stock TA.
 */
#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/of_platform.h>
#include <linux/pinctrl/consumer.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <linux/spi/spi.h>
#include <linux/uaccess.h>
#include <net/netlink.h>
#include <net/sock.h>
#include "goodix-abi.h"
#include "mtk_disp_notify.h"
#include "teei_fp.h"

#define GF_NAME "goodix_fp"
#define GF_VFP_UV 3000000

struct goodix {
	struct device dev;
	struct cdev cdev;
	struct spi_device *spi;
	struct platform_device *fp;
	struct regulator *vfp;
	struct pinctrl *pins;
	struct pinctrl_state *high, *low, *eint;
	struct notifier_block display;
	struct sock *nl;
	int irq;
	struct mutex control;
	unsigned int users, clocks;
	bool initialized, powered, enabled, wake, dead;
	struct gf_ioc_chip_info info;
};

static dev_t gf_devt;
static const struct class gf_class = { .name = GF_NAME };

/* One J10 sensor. Only the opening process may register its own port. */
static DEFINE_SPINLOCK(gf_peer_lock);
static struct pid *gf_owner;
static u32 gf_port;

static void gf_receive(struct sk_buff *skb)
{
	if (skb->len < NLMSG_HDRLEN || !NETLINK_CB(skb).portid)
		return;
	guard(spinlock)(&gf_peer_lock);
	if (gf_owner && task_tgid(current) == gf_owner)
		gf_port = NETLINK_CB(skb).portid;
}

static void gf_notify(struct goodix *gf, u8 event)
{
	struct sk_buff *skb;
	struct nlmsghdr *nlh;
	u32 port;

	if (!READ_ONCE(gf->initialized))
		return;
	scoped_guard(spinlock, &gf_peer_lock)
		port = gf_port;
	if (!port)
		return;
	skb = nlmsg_new(GF_MSG_SIZE, GFP_KERNEL);
	if (!skb)
		return;
	nlh = nlmsg_put(skb, 0, 0, 0, GF_MSG_SIZE, 0);
	if (!nlh) {
		kfree_skb(skb);
		return;
	}
	memset(nlmsg_data(nlh), 0, GF_MSG_SIZE);
	*(u8 *)nlmsg_data(nlh) = event;
	nlmsg_unicast(gf->nl, skb, port);
}

static irqreturn_t gf_irq(int irq, void *data)
{
	struct goodix *gf = data;

	pm_wakeup_event(&gf->spi->dev, 2000);
	gf_notify(gf, GF_NETLINK_IRQ);
	return IRQ_HANDLED;
}

static int gf_display(struct notifier_block *nb, unsigned long event, void *data)
{
	struct goodix *gf = container_of(nb, struct goodix, display);

	if (event != MTK_DISP_EVENT_BLANK || !data)
		return NOTIFY_DONE;
	switch (*(int *)data) {
	case MTK_DISP_BLANK_UNBLANK:
		gf_notify(gf, GF_NETLINK_SCREEN_ON);
		break;
	case MTK_DISP_BLANK_POWERDOWN:
		gf_notify(gf, GF_NETLINK_SCREEN_OFF);
		break;
	}
	return NOTIFY_OK;
}

/* Separate CS cycles with the same 5 us post-transfer delays as J10 4.14. */
static int gf_xfer(struct spi_device *spi, u8 *tx, u8 *rx, u32 len)
{
	struct spi_transfer xfer = {
		.tx_buf = tx,
		.rx_buf = rx,
		.len = len,
		.speed_hz = 1000000,
		.delay = { .value = 5, .unit = SPI_DELAY_UNIT_USECS },
	};
	struct spi_message msg;
	int ret;

	spi_message_init_with_transfers(&msg, &xfer, 1);
	ret = spi_sync(spi, &msg);
	if (ret)
		return ret;
	return msg.actual_length == len ? 0 : -EIO;
}

static int gf_identify(struct spi_device *spi)
{
	u8 *tx, *rx;
	int ret;

	tx = kzalloc(8, GFP_KERNEL);
	if (!tx)
		return -ENOMEM;
	rx = kzalloc(8, GFP_KERNEL);
	if (!rx) {
		kfree(tx);
		return -ENOMEM;
	}
	tx[0] = 0xf0;
	ret = gf_xfer(spi, tx, NULL, 3);
	if (!ret) {
		tx[0] = 0xf1;
		ret = gf_xfer(spi, tx, rx, 5);
	}
	if (!ret && (rx[1] != 0x12 || rx[2] != 0x12))
		ret = -ENODEV;
	kfree(rx);
	kfree(tx);
	return ret;
}

/* The 6.18 controller owns its gate through runtime PM. */
static int gf_clock(struct goodix *gf, bool enable)
{
	struct device *host = gf->spi->controller->dev.parent;
	int ret;

	if (enable) {
		if (gf->clocks == UINT_MAX)
			return -EOVERFLOW;
		if (!gf->clocks) {
			ret = pm_runtime_resume_and_get(host);
			if (ret < 0)
				return ret;
		}
		gf->clocks++;
	} else if (gf->clocks && !--gf->clocks) {
		pm_runtime_put(host);
	}
	return 0;
}

static void gf_drop_clock(struct goodix *gf)
{
	if (gf->clocks) {
		gf->clocks = 1;
		gf_clock(gf, false);
	}
}

static int gf_reset(struct goodix *gf, unsigned int low_ms, unsigned int high_ms)
{
	int ret;

	ret = pinctrl_select_state(gf->pins, gf->low);
	if (ret)
		return ret;
	msleep(low_ms);
	ret = pinctrl_select_state(gf->pins, gf->high);
	if (!ret)
		msleep(high_ms);
	return ret;
}

static int gf_irq_set(struct goodix *gf, bool on)
{
	int ret;

	if (on == gf->enabled)
		return 0;
	if (on) {
		if (!gf->initialized || !gf->powered)
			return -EPIPE;
		if (!gf->wake) {
			ret = enable_irq_wake(gf->irq);
			if (ret)
				return ret;
			gf->wake = true;
		}
		enable_irq(gf->irq);
	} else {
		disable_irq(gf->irq);
		if (gf->wake && !disable_irq_wake(gf->irq))
			gf->wake = false;
	}
	gf->enabled = on;
	return 0;
}

/* As on 4.14, VFP remains regulated while bound. Reset gates the sensor. */
static int gf_power(struct goodix *gf, bool on)
{
	int ret;

	if (gf->powered == on)
		return 0;
	if (on) {
		ret = gf_reset(gf, 15, 1);
	} else {
		gf_irq_set(gf, false);
		gf_drop_clock(gf);
		ret = pinctrl_select_state(gf->pins, gf->low);
	}
	if (!ret)
		gf->powered = on;
	return ret;
}

static void gf_exit_session(struct goodix *gf)
{
	WRITE_ONCE(gf->initialized, false);
	gf_irq_set(gf, false);
	gf_drop_clock(gf);
	memset(&gf->info, 0, sizeof(gf->info));
	scoped_guard(spinlock, &gf_peer_lock)
		gf_port = 0;
}

static long gf_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct goodix *gf = file->private_data;
	void __user *user = (void __user *)arg;
	struct gf_ioc_chip_info info;
	u8 route = GF_NETLINK_ROUTE;
	u8 update = 0;

	if (cmd == GF_IOC_INIT && copy_to_user(user, &route, 1))
		return -EFAULT;
	if (cmd == GF_IOC_CHIP_INFO && copy_from_user(&info, user, sizeof(info)))
		return -EFAULT;
	scoped_guard(mutex, &gf->control) {
		if (gf->dead)
			return -ENODEV;
		switch (cmd) {
		case GF_IOC_INIT:
			WRITE_ONCE(gf->initialized, true);
			return 0;
		case GF_IOC_EXIT:
			gf_exit_session(gf);
			return 0;
		case GF_IOC_RESET:
			return gf->powered ? gf_reset(gf, 5, 60) : -EPIPE;
		case GF_IOC_ENABLE_IRQ:
		case GF_IOC_DISABLE_IRQ:
			return gf_irq_set(gf, cmd == GF_IOC_ENABLE_IRQ);
		case GF_IOC_ENABLE_SPI_CLK:
		case GF_IOC_DISABLE_SPI_CLK:
			return gf_clock(gf, cmd == GF_IOC_ENABLE_SPI_CLK);
		case GF_IOC_ENABLE_POWER:
		case GF_IOC_DISABLE_POWER:
			return gf_power(gf, cmd == GF_IOC_ENABLE_POWER);
		case GF_IOC_CHIP_INFO:
			gf->info = info;
			return 0;
		case GF_IOC_GET_FW_INFO:
			/* Stock G6 does not request an REE firmware update. */
			break;
		default:
			return -ENOTTY;
		}
	}
	return copy_to_user(user, &update, 1) ? -EFAULT : 0;
}

static int gf_open(struct inode *inode, struct file *file)
{
	struct goodix *gf = container_of(inode->i_cdev, struct goodix, cdev);
	int ret;

	guard(mutex)(&gf->control);
	if (gf->dead)
		return -ENODEV;
	if (gf->users && gf_owner != task_tgid(current))
		return -EBUSY;
	ret = gf_power(gf, true);
	if (ret)
		return ret;
	if (!gf->users++) {
		guard(spinlock)(&gf_peer_lock);
		gf_owner = get_pid(task_tgid(current));
	}
	file->private_data = gf;
	return nonseekable_open(inode, file);
}

static void gf_forget_peer(void)
{
	struct pid *owner;

	scoped_guard(spinlock, &gf_peer_lock) {
		owner = gf_owner;
		gf_owner = NULL;
		gf_port = 0;
	}
	put_pid(owner);
}

static int gf_close(struct inode *inode, struct file *file)
{
	struct goodix *gf = file->private_data;

	guard(mutex)(&gf->control);
	if (!--gf->users && !gf->dead) {
		gf_exit_session(gf);
		gf_power(gf, false);
		gf_forget_peer();
	}
	return 0;
}

static const struct file_operations gf_fops = {
	.owner = THIS_MODULE,
	.open = gf_open,
	.release = gf_close,
	.unlocked_ioctl = gf_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static int gf_pins(struct goodix *gf)
{
	struct device_node *np;
	struct platform_device *fp;
	struct pinctrl *pins;
	int ret;

	np = of_find_node_by_path("/fingerprint");
	if (!np)
		return -ENODEV;
	if (!of_device_is_compatible(np, "mediatek,goodix-fp")) {
		of_node_put(np);
		return -ENODEV;
	}
	fp = of_find_device_by_node(np);
	of_node_put(np);
	if (!fp)
		return -EPROBE_DEFER;
	gf->irq = platform_get_irq(fp, 0);
	if (gf->irq < 0) {
		ret = gf->irq;
		goto put;
	}
	pins = pinctrl_get(&fp->dev);
	if (IS_ERR(pins)) {
		ret = PTR_ERR(pins);
		goto put;
	}
	gf->low = pinctrl_lookup_state(pins, "reset_low");
	gf->high = pinctrl_lookup_state(pins, "reset_high");
	gf->eint = pinctrl_lookup_state(pins, "eint_init");
	ret = PTR_ERR_OR_ZERO(gf->low) ?: PTR_ERR_OR_ZERO(gf->high) ?:
		PTR_ERR_OR_ZERO(gf->eint);
	if (!ret)
		ret = pinctrl_select_state(pins, gf->eint);
	if (!ret)
		ret = pinctrl_select_state(pins, gf->low);
	if (ret) {
		pinctrl_put(pins);
		goto put;
	}
	gf->pins = pins;
	gf->fp = fp;
	return 0;
put:
	put_device(&fp->dev);
	return ret;
}

static void gf_release(struct device *dev)
{
	kfree(container_of(dev, struct goodix, dev));
}

static void gf_stop(struct goodix *gf)
{
	guard(mutex)(&gf->control);
	gf->dead = true;
	gf_exit_session(gf);
	gf_forget_peer();
	if (gf->wake)
		disable_irq_wake(gf->irq);
	gf_power(gf, false);
}

static int gf_probe(struct spi_device *spi)
{
	struct netlink_kernel_cfg cfg = { .input = gf_receive };
	struct device *dev = &spi->dev;
	struct goodix *gf;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") || !dev->of_node ||
	    !of_device_is_compatible(dev->of_node->parent, "xiaomi,cezanne-spi1") ||
	    spi->controller->bus_num != 1 || spi_get_chipselect(spi, 0) != 0 ||
	    !of_property_present(dev->of_node, "vfp-supply"))
		return -ENODEV;

	spi->mode = SPI_MODE_0;
	spi->bits_per_word = 8;
	spi->max_speed_hz = 1000000;
	ret = spi_setup(spi);
	if (ret)
		return ret;
	gf = kzalloc(sizeof(*gf), GFP_KERNEL);
	if (!gf)
		return -ENOMEM;
	gf->spi = spi;
	mutex_init(&gf->control);
	device_initialize(&gf->dev);
	gf->dev.devt = gf_devt;
	gf->dev.parent = dev;
	gf->dev.class = &gf_class;
	gf->dev.release = gf_release;
	ret = dev_set_name(&gf->dev, GF_NAME);
	if (ret)
		goto put;
	cdev_init(&gf->cdev, &gf_fops);
	gf->cdev.owner = THIS_MODULE;

	gf->vfp = devm_regulator_get_optional(dev, "vfp");
	if (IS_ERR(gf->vfp)) {
		ret = PTR_ERR(gf->vfp);
		goto put;
	}
	ret = gf_pins(gf);
	if (ret)
		goto put;
	ret = regulator_set_voltage(gf->vfp, GF_VFP_UV, GF_VFP_UV);
	if (ret)
		goto pins;
	ret = regulator_enable(gf->vfp);
	if (ret)
		goto pins;
	ret = regulator_get_voltage(gf->vfp);
	if (ret != GF_VFP_UV) {
		ret = ret < 0 ? ret : -ERANGE;
		goto off;
	}
	ret = gf_power(gf, true);
	if (ret)
		goto off;
	ret = gf_identify(spi);
	if (ret) {
		dev_err(dev, "G6 SPI ID read or check failed: %d\n", ret);
		goto off;
	}

	ret = device_init_wakeup(dev, true);
	if (ret)
		goto off;
	gf->nl = netlink_kernel_create(&init_net, GF_NETLINK_ROUTE, &cfg);
	if (!gf->nl) {
		ret = -EADDRINUSE;
		goto wake;
	}
	ret = request_threaded_irq(gf->irq, NULL, gf_irq, IRQF_TRIGGER_RISING |
				   IRQF_ONESHOT | IRQF_NO_AUTOEN, "goodix_fp_irq", gf);
	if (ret)
		goto nl;
	gf->display.notifier_call = gf_display;
	ret = mtk_disp_notifier_register(GF_NAME, &gf->display);
	if (ret)
		goto irq;
	ret = j10_teei_goodix_detected();
	if (ret) {
		dev_err(dev, "Goodix TA selection failed: %d\n", ret);
		goto display;
	}
	ret = cdev_device_add(&gf->cdev, &gf->dev);
	if (ret) {
		gf_stop(gf);
		goto display;
	}
	spi_set_drvdata(spi, gf);
	dev_info(dev, "J10 Goodix G6 detected, irq %d, netlink %d\n",
		 gf->irq, GF_NETLINK_ROUTE);
	return 0;
display:
	mtk_disp_notifier_unregister(&gf->display);
irq:
	free_irq(gf->irq, gf);
nl:
	netlink_kernel_release(gf->nl);
wake:
	device_init_wakeup(dev, false);
off:
	pinctrl_select_state(gf->pins, gf->low);
	regulator_disable(gf->vfp);
pins:
	pinctrl_put(gf->pins);
	put_device(&gf->fp->dev);
put:
	put_device(&gf->dev);
	return dev_err_probe(dev, ret, "Goodix G6 unavailable\n");
}

static void gf_remove(struct spi_device *spi)
{
	struct goodix *gf = spi_get_drvdata(spi);

	gf_stop(gf);
	cdev_device_del(&gf->cdev, &gf->dev);
	mtk_disp_notifier_unregister(&gf->display);
	free_irq(gf->irq, gf);
	netlink_kernel_release(gf->nl);
	device_init_wakeup(&spi->dev, false);
	regulator_disable(gf->vfp);
	pinctrl_put(gf->pins);
	put_device(&gf->fp->dev);
	put_device(&gf->dev);
}

static const struct of_device_id gf_match[] = {
	{ .compatible = "goodix,goodix-fp" },
	{}
};
static const struct spi_device_id gf_ids[] = {
	{ "goodix-fp" },
	{}
};
static struct spi_driver gf_driver = {
	.driver = {
		.name = GF_NAME,
		.of_match_table = gf_match,
	},
	.id_table = gf_ids,
	.probe = gf_probe,
	.remove = gf_remove,
};

static int __init gf_init(void)
{
	int ret;

	ret = alloc_chrdev_region(&gf_devt, 0, 1, GF_NAME);
	if (ret)
		return ret;
	ret = class_register(&gf_class);
	if (ret)
		goto free;
	ret = spi_register_driver(&gf_driver);
	if (!ret)
		return 0;
	class_unregister(&gf_class);
free:
	unregister_chrdev_region(gf_devt, 1);
	return ret;
}
module_init(gf_init);

static void __exit gf_exit(void)
{
	spi_unregister_driver(&gf_driver);
	class_unregister(&gf_class);
	unregister_chrdev_region(gf_devt, 1);
}
module_exit(gf_exit);

MODULE_DESCRIPTION("J10 Goodix G6 hardware control for the stock TEE HAL");
MODULE_LICENSE("GPL");
