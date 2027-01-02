// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne IMX682 diagnostics. No sensor power, clock or pin claims at boot. */
#include <linux/capability.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>

static unsigned int j10_main_id;
#include "j10-probe.h"
#include "j10-query.h"

static DEFINE_MUTEX(identify_lock);
static bool attempted;
static int status = -ENODEV;

/*
 * A failed cleanup must never cause a second power cycle on the next ioctl.
 * Keep the result for this module lifetime. Never register the production
 * node until all physical cameras and the ISP are supported.
 */
static int identify_once(void)
{
	struct wakeup_source *wake;

	mutex_lock(&identify_lock);
	if (attempted)
		goto out;
	wake = wakeup_source_register(NULL, KBUILD_MODNAME);
	if (!wake) {
		mutex_unlock(&identify_lock);
		return -ENOMEM;
	}
	attempted = true;
	__pm_stay_awake(wake);
	status = platform_driver_probe(&j10_driver, j10_probe);
	if (!status) {
		platform_driver_unregister(&j10_driver);
		if (j10_main_id != IMX682_ID)
			status = -ENODEV;
	}
	__pm_relax(wake);
	wakeup_source_unregister(wake);
out:
	mutex_unlock(&identify_lock);
	return status;
}

static long idle_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct j10_request q;
	void __user *ptr = (void __user *)arg;
	u32 len;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (cmd != J10_FEATURE && cmd != J10_GETINFO2)
		return -ENOTTY;
	if (copy_from_user(&q, ptr, sizeof(q)))
		return -EFAULT;
	if (q.index)
		return -ENODEV;
	if (cmd == J10_FEATURE && q.feature == J10_SET_DRIVER) {
		if (copy_from_user(&len, u64_to_user_ptr(q.aux), sizeof(len)) ||
		    !q.payload || !access_ok(u64_to_user_ptr(q.payload), sizeof(struct j10_driver_info)))
			return -EFAULT;
		if (len != sizeof(struct j10_driver_info))
			return -EINVAL;
		ret = identify_once();
		if (ret)
			return ret;
	}
	mutex_lock(&identify_lock);
	ret = status;
	mutex_unlock(&identify_lock);
	return ret ?: j10_query(cmd, ptr, j10_main_id);
}

static const struct file_operations idle_ops = {
	.owner = THIS_MODULE,
	.open = nonseekable_open,
	.unlocked_ioctl = idle_ioctl,
};

static struct miscdevice idle_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "j10-kd-camera",
	.mode = 0600,
	.fops = &idle_ops,
};

static int __init idle_init(void)
{
	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	return misc_register(&idle_dev);
}
module_init(idle_init);

static void __exit idle_exit(void)
{
	misc_deregister(&idle_dev);
}
module_exit(idle_exit);

MODULE_DESCRIPTION("Cezanne deferred IMX682 identification and descriptor queries");
MODULE_LICENSE("GPL");
