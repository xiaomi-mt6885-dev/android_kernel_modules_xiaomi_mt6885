// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne VCU software transport. Does not own the vcodec MMIO windows. */
#include <linux/capability.h>
#include <linux/compat.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include "query.h"

static_assert(sizeof(struct j10_ipi) == 88);
static_assert(sizeof(struct j10_run) == 28);
static_assert(sizeof(struct j10_query_req) == 24);
static_assert(sizeof(struct j10_query_ack) == 40);
static_assert(sizeof(struct j10_query) == 4620);
static DEFINE_MUTEX(lock);
static DECLARE_WAIT_QUEUE_HEAD(events);
static struct j10_run daemon_caps;
static struct j10_slot lanes[2];
static bool opened, aborted;
static u64 session;
static u32 query_tag, commit_base, commit_len;
static u8 *dmem;

static void uncommit(struct vm_area_struct *vma)
{
	mutex_lock(&lock);
	commit_base = commit_len = 0;
	mutex_unlock(&lock);
}

static int refuse_split(struct vm_area_struct *vma, unsigned long addr)
{
	return -EINVAL;
}

static int refuse_move(struct vm_area_struct *vma)
{
	return -EINVAL;
}

static const struct vm_operations_struct commit_ops = {
	.close = uncommit,
	.may_split = refuse_split,
	.mremap = refuse_move,
};

static int j10_mmap(struct file *file, struct vm_area_struct *vma)
{
	unsigned long len = vma->vm_end - vma->vm_start;
	bool commit = vma->vm_pgoff == (J10_DMEM_COMMIT >> PAGE_SHIFT);
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (!(vma->vm_flags & VM_SHARED) || vma->vm_flags & VM_EXEC ||
	    (!commit && vma->vm_pgoff != (J10_DMEM_ALLOC >> PAGE_SHIFT)))
		return -EINVAL;
	ret = j10_dmem_range(commit ? J10_DMEM_COMMIT : J10_DMEM_ALLOC,
			     vma->vm_start, len);
	if (ret)
		return ret;
	mutex_lock(&lock);
	if (aborted) {
		ret = -EPIPE;
		goto out;
	}
	if (commit && (commit_base || lanes[0].state || lanes[1].state)) {
		ret = -EBUSY;
		goto out;
	}
	if (!dmem) {
		dmem = vmalloc_user(J10_DMEM_SIZE);
		if (!dmem) {
			ret = -ENOMEM;
			goto out;
		}
	}
	vm_flags_clear(vma, VM_MAYEXEC);
	vm_flags_set(vma, VM_DONTCOPY | VM_DONTDUMP | VM_DONTEXPAND);
	ret = remap_vmalloc_range(vma, dmem, 0);
	if (!ret && commit) {
		vma->vm_ops = &commit_ops;
		commit_base = vma->vm_start;
		commit_len = len;
	}
out:
	mutex_unlock(&lock);
	return ret;
}

static void disconnect(void)
{
	lockdep_assert_held(&lock);
	session++;
	memset(lanes, 0, sizeof(lanes));
	memset(&daemon_caps, 0, sizeof(daemon_caps));
	aborted = true;
	wake_up_all(&events);
}

static int j10_open(struct inode *ino, struct file *f)
{
	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	mutex_lock(&lock);
	if (opened) {
		mutex_unlock(&lock);
		return -EBUSY;
	}
	opened = true;
	aborted = false;
	mutex_unlock(&lock);
	return 0;
}

static int j10_release(struct inode *ino, struct file *f)
{
	mutex_lock(&lock);
	disconnect();
	/* Mappings hold file references until the final VMA closes. */
	vfree(dmem);
	dmem = NULL;
	commit_base = commit_len = 0;
	opened = false;
	mutex_unlock(&lock);
	return 0;
}

int j10_vcu_caps(struct j10_run *run)
{
	if (!run)
		return -EINVAL;
	mutex_lock(&lock);
	*run = daemon_caps;
	mutex_unlock(&lock);
	return run->signaled ? 0 : -ENOTCONN;
}
EXPORT_SYMBOL_GPL(j10_vcu_caps);

static int transfer(struct j10_ipi *msg, struct j10_query *query)
{
	struct j10_slot *slot;
	int ret, lane;
	long left;
	u64 token;
	u32 tag = 0;

	if (!msg)
		return -EINVAL;
	mutex_lock(&lock);
	if (query) {
		if (++query_tag > 0x7fffffff)
			query_tag = 1;
		tag = query_tag;
		ret = j10_prepare_query(msg, query, tag);
		if (ret)
			goto out;
		if (!commit_base) {
			ret = -ENXIO;
			goto out;
		}
	}
	lane = j10_lane(msg->id);
	if (lane < 0) {
		ret = lane;
		goto out;
	}
	slot = &lanes[lane];
	token = session;
	ret = daemon_caps.signaled ? j10_enqueue(slot, msg) : -ENOTCONN;
	if (ret)
		goto out;
	wake_up_all(&events);
	mutex_unlock(&lock);

	left = wait_event_interruptible_timeout(events,
			READ_ONCE(session) != token ||
			READ_ONCE(slot->state) == J10_ACK,
			msecs_to_jiffies(5000));
	mutex_lock(&lock);
	if (session != token) {
		ret = -ECONNRESET;
	} else if (slot->state == J10_ACK) {
		*msg = slot->msg;
		if (query)
			ret = j10_finish_query(msg, query, tag, dmem, commit_base, commit_len);
		memset(slot, 0, sizeof(*slot));
	} else {
		/* A12 has no sequence field. A late ACK must not satisfy a new job. */
		disconnect();
		ret = left < 0 ? -EINTR : -ETIMEDOUT;
	}
out:
	mutex_unlock(&lock);
	return ret;
}

int j10_vcu_xfer(struct j10_ipi *msg)
{
	return transfer(msg, NULL);
}
EXPORT_SYMBOL_GPL(j10_vcu_xfer);

int j10_vcu_query(struct j10_query *query)
{
	struct j10_ipi msg;

	if (!query)
		return -EINVAL;
	query->count = 0;
	return transfer(&msg, query);
}
EXPORT_SYMBOL_GPL(j10_vcu_query);

static int query_ioctl(void __user *ptr)
{
	struct j10_query *q = kzalloc(sizeof(*q), GFP_KERNEL);
	int ret;

	if (!q)
		return -ENOMEM;
	if (copy_from_user(q, ptr, offsetof(struct j10_query, count))) {
		ret = -EFAULT;
		goto out;
	}
	ret = j10_vcu_query(q);
	if (!ret && copy_to_user(ptr, q, sizeof(*q)))
		ret = -EFAULT;
out:
	kfree(q);
	return ret;
}

static int post(const struct j10_ipi *obj)
{
	struct j10_run hello;
	int lane;

	lockdep_assert_held(&lock);
	if (aborted)
		return -EPIPE;
	if (!obj->id) {
		if (obj->len < sizeof(hello) || obj->len > sizeof(obj->buf))
			return -EINVAL;
		memcpy(&hello, obj->buf, sizeof(hello));
		if (hello.signaled > 1)
			return -EINVAL;
		if (!hello.signaled)
			disconnect();
		else if (daemon_caps.signaled)
			return -EALREADY;
		else
			daemon_caps = hello;
		return 0;
	}
	lane = j10_lane(obj->id);
	return lane < 0 ? lane : j10_reply(&lanes[lane], obj);
}

static int fetch(int lane, void __user *arg)
{
	struct j10_slot *slot = &lanes[lane];
	struct j10_ipi obj;
	int ret;
	long left;

	left = wait_event_interruptible_timeout(events,
			READ_ONCE(aborted) ||
			READ_ONCE(slot->state) == J10_SENT,
			msecs_to_jiffies(5000));
	if (left <= 0)
		return left < 0 ? -EINTR : -ETIMEDOUT;
	mutex_lock(&lock);
	if (aborted)
		ret = -EPIPE;
	else if (slot->state != J10_SENT)
		ret = -EAGAIN;
	else {
		/* Caller holds an open file reference. Disconnect poisons it
		 * until the last close. Do not hold lock over a user fault.
		 */
		slot->state = J10_FETCHING;
		obj = slot->msg;
		mutex_unlock(&lock);
		ret = copy_to_user(arg, &obj, sizeof(obj)) ? -EFAULT : 0;
		mutex_lock(&lock);
		if (aborted)
			ret = -EPIPE;
		else if (ret) {
			slot->state = J10_SENT;
			wake_up_all(&events);
		} else {
			slot->state = J10_FETCHED;
		}
	}
	mutex_unlock(&lock);
	return ret;
}

static long j10_ioctl(struct file *f, unsigned int op, unsigned long addr)
{
	void __user *ptr = (void __user *)addr;
	struct j10_ipi obj;
	struct j10_run caps;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	switch (op) {
	case J10_VCU_QUERY:
		return query_ioctl(ptr);
	case J10_VCU_RUN:
		ret = j10_vcu_caps(&caps);
		if (ret)
			return ret;
		return copy_to_user(ptr, &caps, sizeof(caps)) ? -EFAULT : 0;
	case J10_VCU_SET:
	case J10_VCU_GET:
	case J10_VCU_XFER:
		if (copy_from_user(&obj, ptr, sizeof(obj)))
			return -EFAULT;
		break;
	default:
		return -ENOTTY;
	}
	if (op == J10_VCU_GET) {
		ret = obj.id ? j10_lane(obj.id) : 0;
		return ret < 0 ? ret : fetch(ret, ptr);
	}
	if (op == J10_VCU_SET) {
		mutex_lock(&lock);
		ret = post(&obj);
		mutex_unlock(&lock);
		if (!ret)
			wake_up_all(&events);
		return ret;
	}
	ret = j10_vcu_xfer(&obj);
	if (ret)
		return ret;
	return copy_to_user(ptr, &obj, sizeof(obj)) ? -EFAULT : 0;
}

static const struct file_operations ops = {
	.owner = THIS_MODULE,
	.open = j10_open,
	.mmap = j10_mmap,
	.release = j10_release,
	.unlocked_ioctl = j10_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};

static struct miscdevice ipi = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "j10-vcu-ipi",
	.fops = &ops,
	.mode = 0600,
};

static int __init j10_init(void)
{
	struct device_node *np;
	u32 id;
	int ret;

	if (!of_device_is_compatible(of_root, "xiaomi,cezanne") ||
	    !of_device_is_compatible(of_root, "mediatek,mt6885"))
		return -ENODEV;
	np = of_find_compatible_node(NULL, NULL, "mediatek-vcu");
	if (!np)
		return -ENODEV;
	ret = of_property_read_u32(np, "mediatek,vcuid", &id);
	if (!ret && (id || !of_device_is_available(np)))
		ret = -ENODEV;
	of_node_put(np);
	return ret ?: misc_register(&ipi);
}

static void __exit j10_exit(void)
{
	misc_deregister(&ipi);
}
module_init(j10_init);
module_exit(j10_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne A12 VCU IPI transport");
