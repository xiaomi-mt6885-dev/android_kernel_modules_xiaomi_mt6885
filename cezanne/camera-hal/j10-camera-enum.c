// SPDX-License-Identifier: GPL-2.0-only
/* Native J10 camera descriptor queries after a one-shot I2C identification. */
#include <linux/miscdevice.h>
#include <linux/uaccess.h>

static unsigned int j10_main_id;
#include "j10-probe.h"
#include "j10-query.h"

static_assert(J10_FEATURE == 0xc018690f);
static_assert(J10_GETINFO2 == 0xc0186941);
static_assert(sizeof(struct j10_driver_info) == 48);

static long j10_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int ret = j10_query(cmd, (void __user *)arg, READ_ONCE(j10_main_id));

	if (!ret && cmd == J10_GETINFO2)
		pr_info_ratelimited("J10 MAIN GETINFO2 delivered to %s\n", current->comm);
	return ret;
}

static const struct file_operations j10_ops = {
	.owner = THIS_MODULE,
	.open = nonseekable_open,
	.unlocked_ioctl = j10_ioctl,
};

static struct miscdevice j10_camera = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "kd_camera_hw",
	.fops = &j10_ops,
	.mode = 0600,
};

static int __init j10_enum_probe(struct platform_device *pdev)
{
	int ret = j10_probe(pdev);

	if (ret)
		return ret;
	if (j10_main_id != IMX682_ID)
		return -ENODEV;
	j10_camera.parent = &pdev->dev;
	return misc_register(&j10_camera);
}

static void j10_enum_remove(struct platform_device *pdev)
{
	WRITE_ONCE(j10_main_id, 0);
	misc_deregister(&j10_camera);
}

static int __init j10_enum_init(void)
{
	j10_driver.remove = j10_enum_remove;
	return platform_driver_probe(&j10_driver, j10_enum_probe);
}

static void __exit j10_enum_exit(void)
{
	platform_driver_unregister(&j10_driver);
}
module_init(j10_enum_init);
module_exit(j10_enum_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 IMX682 read-only camera enumeration");
