// SPDX-License-Identifier: GPL-2.0-only
/* Inspect the LK directory without claiming any VPU core or DMA resources. */
#include <linux/capability.h>
#include <linux/compat.h>
#include <linux/fs.h>
#include <linux/io.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/of_reserved_mem.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "vpu.h"

static_assert(sizeof(struct j10_header) == 100);
static_assert(sizeof(struct j10_pre) == 64);
static_assert(sizeof(struct j10_algo) == 44);

static int read_layout(struct j10_layout *l, phys_addr_t *base)
{
	static const char * const cores[] = {
		"mediatek,vpu_core0", "mediatek,vpu_core1", "mediatek,vpu_core2"
	};
	struct device_node *np;
	struct reserved_mem *res;
	struct resource range;
	u32 phy = 0;
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(cores); i++) {
		u32 id;

		np = of_find_compatible_node(NULL, NULL, cores[i]);
		if (!np)
			return -ENODEV;
		ret = !of_device_is_available(np) ||
		      of_property_read_u32(np, "id", &id) || id != i ||
		      of_property_read_u32_array(np, "iram-data", l->iram[i], 3);
		if (!i)
			ret = ret || of_property_read_u32(np, "bin-phy-addr", &phy) ||
				of_property_read_u32(np, "bin-size", &l->size) ||
				of_property_read_u32(np, "img-head", &l->head) ||
				of_property_read_u32(np, "pre-bin", &l->pre) ||
				of_property_read_u32_array(np, "algo", l->algo, 3);
		of_node_put(np);
		if (ret)
			return -ENODATA;
	}
	if (j10_layout_check(l) || !phy || !IS_ALIGNED(phy, PAGE_SIZE) ||
	    !IS_ALIGNED(l->head, PAGE_SIZE) || !IS_ALIGNED(l->pre, PAGE_SIZE) ||
	    (u64)phy + l->size > BIT_ULL(32))
		return -EINVAL;
	np = of_find_compatible_node(NULL, NULL, "mediatek,vpu_binary");
	if (!np)
		return -ENODEV;
	res = of_reserved_mem_lookup(np);
	ret = !res || !of_device_is_available(np) ||
	      !of_property_read_bool(np, "no-map") || of_property_read_bool(np, "reusable") ||
	      of_address_to_resource(np, 0, &range) ||
	      res->base != phy || res->size != l->size ||
	      range.start != phy || resource_size(&range) != l->size;
	of_node_put(np);
	if (ret)
		return -EINVAL;
	*base = phy;
	for (i = l->head; i < l->pre; i += PAGE_SIZE)
		if (pfn_is_map_memory(PHYS_PFN(*base + i)))
			return -EBUSY;
	return 0;
}

static int scan(const struct j10_layout *l, phys_addr_t base,
		struct j10_image out[VPU_IMAGES])
{
	u32 len = l->pre - l->head;
	void __iomem *mem;
	void *dir;
	int ret;

	dir = kvmalloc(len, GFP_KERNEL);
	if (!dir)
		return -ENOMEM;
	mem = ioremap_wc(base + l->head, len);
	if (!mem) {
		kvfree(dir);
		return -ENOMEM;
	}
	memcpy_fromio(dir, mem, len);
	iounmap(mem);
	ret = j10_index(l, dir, len, out);
	kvfree(dir);
	return ret;
}

static long vpu_ioctl(struct file *f, unsigned int op, unsigned long addr)
{
	struct j10_layout l = {};
	struct j10_image images[VPU_IMAGES];
	void __user *user = (void __user *)addr;
	phys_addr_t base;
	int ret;

	if (op != J10_VPU_LAYOUT && op != J10_VPU_INDEX)
		return -ENOTTY;
	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	ret = read_layout(&l, &base);
	if (ret)
		return ret;
	if (op == J10_VPU_LAYOUT)
		return copy_to_user(user, &l, sizeof(l)) ? -EFAULT : 0;
	if (!capable(CAP_SYS_RAWIO))
		return -EPERM;
	ret = scan(&l, base, images);
	if (ret)
		return ret;
	return copy_to_user(user, images, sizeof(images)) ? -EFAULT : 0;
}

static const struct file_operations ops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = vpu_ioctl,
	.compat_ioctl = compat_ptr_ioctl,
};
static struct miscdevice misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "j10-vpu-dir",
	.fops = &ops,
	.mode = 0400,
};
static int __init j10_init(void)
{
	if (!of_device_is_compatible(of_root, "xiaomi,cezanne") ||
	    !of_device_is_compatible(of_root, "mediatek,mt6885"))
		return -ENODEV;
	return misc_register(&misc);
}

static void __exit j10_exit(void)
{
	misc_deregister(&misc);
}
module_init(j10_init);
module_exit(j10_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 APUSYS VPU LK preload directory");
