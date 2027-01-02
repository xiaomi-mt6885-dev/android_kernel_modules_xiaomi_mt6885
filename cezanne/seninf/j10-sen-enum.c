// SPDX-License-Identifier: GPL-2.0-only
/* Explicitly loaded, enumeration-only J10 SENINF driver.
 *
 * The 64-bit J10 HAL maps two windows, then checks 13 CAM muxes. Initialize
 * and sample the three relevant registers in a finite, exclusive hardware transaction.
 * No MMIO is exposed to user space. No PHY access or sensor streaming.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt
#include <linux/capability.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/uaccess.h>
#include "j10-sen-hw.h"
#include "j10-sen-abi.h"
#include "j10-sen-mux.h"

static_assert(SEN_RANGES == 0xc0187328);
static_assert(SEN_SET_MCLK == 0xc00c733c);
static_assert(SEN_FREQS == 0xc02c7364);
static_assert(SEN_CUR_FREQ == 0xc0047369);

static struct sen hw;
static DEFINE_MUTEX(sen_mutex);
static bool faulted, opened, tg_held;

static int sample_mux(struct sen *s, unsigned int *page)
{
	int ret, off;

	ret = sen_clocks();
	if (ret)
		return ret;
	ret = sen_up(s);
	if (ret)
		return ret;
	ret = sen_gates(s);
	if (!ret) {
		int disable;

		ret = sen_mux_init(s, page);
		disable = sen_disable(s);
		if (disable)
			ret = disable;
	}
	off = sen_down(s);
	if (off) {
		pr_err("power down failed: %d\n", off);
		return off;
	}
	return ret;
}

static int sen_open(struct inode *ino, struct file *file)
{
	struct page *page;
	int ret;

#ifdef J10_IDLE
	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
#endif
	ret = nonseekable_open(ino, file);
	if (ret)
		return ret;
	mutex_lock(&sen_mutex);
	if (faulted || opened) {
		ret = faulted ? -EIO : -EBUSY;
		goto out;
	}
#ifdef J10_IDLE
	/* Keep MMIO, clocks and CAM ownership entirely out of boot. */
	ret = sen_map(&hw, true);
	if (!ret)
		ret = preflight(&hw);
	if (ret)
		goto out;
#endif
	page = alloc_page(GFP_KERNEL | __GFP_ZERO);
	if (!page) {
		ret = -ENOMEM;
		goto out;
	}
	__pm_stay_awake(hw.wake);
	ret = sample_mux(&hw, page_address(page));
	if (preflight(&hw)) {
		faulted = true;
		sen_log(&hw, "handoff lost");
		ret = -EIO;
	}
	__pm_relax(hw.wake);
	if (ret) {
		put_page(page);
		pr_err_ratelimited("sample failed: %d\n", ret);
		goto out;
	}
	file->private_data = page;
	opened = true;
	pr_info_ratelimited("idle MUX sampled, CAM off, opener=%s\n", current->comm);
out:
#ifdef J10_IDLE
	if (!opened) {
		sen_unmap(&hw);
		memset(&hw, 0, sizeof(hw));
	}
#endif
	mutex_unlock(&sen_mutex);
	return ret;
}

static int sen_release(struct inode *ino, struct file *file)
{
	mutex_lock(&sen_mutex);
	put_page(file->private_data);
#ifdef J10_IDLE
	sen_unmap(&hw);
	memset(&hw, 0, sizeof(hw));
#endif
	tg_held = false;
	opened = false;
	mutex_unlock(&sen_mutex);
	return 0;
}

static long sen_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	void __user *u = (void __user *)arg;
	/* sen_parents() requires CAM selector 3, UNIVPLL = 2496 MHz,
	 * no postdivider. This port has exactly one clock point.
	 */
	const struct sen_freqs freq = { .count = 1, .mhz = { 2496 / 4 } };
	struct sen_mclk m;
	int ret;

	if (cmd == SEN_RANGES)
		return copy_to_user(u, &sen_abi, sizeof(sen_abi)) ? -EFAULT : 0;
	if (!sen_parents(&hw))
		return -EHOSTDOWN;
	switch (cmd) {
	case SEN_FREQS:
		return copy_to_user(u, &freq, sizeof(freq)) ? -EFAULT : 0;
	case SEN_CUR_FREQ:
		return put_user(freq.mhz[0], (unsigned int __user *)u);
	case SEN_SET_MCLK:
		if (copy_from_user(&m, u, sizeof(m)))
			return -EFAULT;
		mutex_lock(&sen_mutex);
		ret = sen_check_tg(&m, rd(&hw, TOP, 0x60));
		if (!ret && m.on == tg_held)
			ret = -EINVAL;
		if (!ret)
			tg_held = m.on;
		mutex_unlock(&sen_mutex);
		return ret;
	default:
		return -ENOTTY;
	}
}

/* Leave the PHY and every other digital page inaccessible. The J10
 * enumeration path needs both VMAs, but never dereferences the PHY.
 */
static vm_fault_t sen_unavailable(struct vm_fault *vmf)
{
	pr_warn_ratelimited("unsupported SENINF page %#lx\n", vmf->pgoff);
	return VM_FAULT_SIGBUS;
}

static const struct vm_operations_struct sen_vm_ops = {
	.fault = sen_unavailable,
};

static int sen_mmap(struct file *file, struct vm_area_struct *vma)
{
	enum sen_window window = sen_window_id(vma->vm_pgoff,
					       vma->vm_end - vma->vm_start);

	if (!window || !(vma->vm_flags & VM_SHARED) ||
	    !(vma->vm_flags & VM_READ) || vma->vm_flags & VM_EXEC)
		return -EINVAL;
	vm_flags_clear(vma, VM_WRITE | VM_MAYWRITE | VM_MAYEXEC);
	vm_flags_set(vma, VM_DONTCOPY | VM_DONTEXPAND | VM_DONTDUMP | VM_MIXEDMAP);
	vma->vm_page_prot = vm_get_page_prot(vma->vm_flags);
	vma->vm_ops = &sen_vm_ops;
	if (window == WINDOW_ANA)
		return 0;
	return vm_insert_page(vma, vma->vm_start, file->private_data);
}

static const struct file_operations sen_fops = {
	.owner = THIS_MODULE,
	.open = sen_open,
	.release = sen_release,
	.unlocked_ioctl = sen_ioctl,
	.mmap = sen_mmap,
};

static struct miscdevice sen_misc = {
	.minor = MISC_DYNAMIC_MINOR,
#ifdef J10_IDLE
	.name = "j10-seninf",
#else
	.name = "seninf",
#endif
	.fops = &sen_fops,
	.mode = 0600,
};

static int __init sen_init(void)
{
#ifdef J10_IDLE
	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885") || PAGE_SIZE != 4096)
		return -ENODEV;
	return misc_register(&sen_misc);
#else
	int ret = sen_map(&hw, true);

	if (!ret)
		ret = preflight(&hw);
	if (!ret)
		ret = misc_register(&sen_misc);
	if (ret)
		sen_unmap(&hw);
	return ret;
#endif
}

static void __exit sen_exit(void)
{
	misc_deregister(&sen_misc);
#ifndef J10_IDLE
	sen_unmap(&hw);
#endif
}

module_init(sen_init);
module_exit(sen_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MT6885 J10 read-only SENINF enumeration");
