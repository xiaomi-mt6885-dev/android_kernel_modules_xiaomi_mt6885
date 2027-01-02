// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne MT6885 capability-only clients for the bench VCU transport. */
#include <linux/capability.h>
#include <linux/compat.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "caps.h"
#include "resources.h"

static struct miscdevice dec, enc;

static long caps_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	void __user *ptr = (void __user *)arg;
	union j10_request req = {};
	struct j10_query *q;
	size_t len;
	int ret;

	if (!capable(CAP_SYS_ADMIN) || (file->f_mode & FMODE_WRITE))
		return -EPERM;
	if (cmd != VIDIOC_ENUM_FMT && cmd != VIDIOC_ENUM_FRAMESIZES)
		return -ENOTTY;
	len = cmd == VIDIOC_ENUM_FMT ? sizeof(req.fmt) : sizeof(req.size);
	if (copy_from_user(&req, ptr, len))
		return -EFAULT;
	q = kzalloc(sizeof(*q), GFP_KERNEL);
	if (!q)
		return -ENOMEM;
	ret = codec_query(file->private_data == &dec ? J10_DEC : J10_ENC, cmd, &req, q);
	kfree(q);
	if (ret)
		return ret;
	return copy_to_user(ptr, &req, len) ? -EFAULT : 0;
}

static const struct file_operations caps_ops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = caps_ioctl,
#ifdef CONFIG_COMPAT
	.compat_ioctl = compat_ptr_ioctl,
#endif
};

static struct miscdevice dec = {
	.minor = MISC_DYNAMIC_MINOR, .name = "j10-vdec-caps", .mode = 0400, .fops = &caps_ops,
};
static struct miscdevice enc = {
	.minor = MISC_DYNAMIC_MINOR, .name = "j10-venc-caps", .mode = 0400, .fops = &caps_ops,
};

static int __init caps_init(void)
{
	int ret;

	if (!board_dt() || !codec_dt(false) || !codec_dt(true))
		return -ENODEV;
	ret = misc_register(&dec);
	if (ret)
		return ret;
	ret = misc_register(&enc);
	if (ret)
		misc_deregister(&dec);
	return ret;
}
module_init(caps_init);

static void __exit caps_exit(void)
{
	misc_deregister(&enc);
	misc_deregister(&dec);
}
module_exit(caps_exit);
MODULE_DESCRIPTION("Cezanne VDEC/VENC read-only QUERY_CAP clients");
MODULE_LICENSE("GPL");
