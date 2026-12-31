// SPDX-License-Identifier: GPL-2.0-only
/* MT6885/J10 LK metadata audit. Does not bind CCCI or map MD image/SMEM. */
#define pr_fmt(fmt) "cez-md-lk: " fmt
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/sizes.h>
#include <linux/slab.h>
#include <linux/unaligned.h>

/* All LK v2+ structures are little-endian, including the DT property. */
struct lk_info {
	u64 base;
	u32 size;
	s32 error, version, count;
	u32 loaded;
	s32 md1_error;
};

struct lk_tag {
	char name[64];
	u32 data, size, next;
};

static bool __init tag_reservation(u64 address)
{
	struct device_node *parent, *node;
	struct resource res;
	bool found = false;

	parent = of_find_node_by_path("/reserved-memory");
	if (!parent)
		return false;
	for_each_available_child_of_node(parent, node) {
		if (!strstr(node->name, "ccci_tag_mem") ||
		    !of_property_read_bool(node, "no-map") ||
		    of_property_read_bool(node, "reusable") ||
		    of_address_to_resource(node, 0, &res))
			continue;
		if (res.start == address && resource_size(&res) == SZ_64K) {
			found = true;
			of_node_put(node);
			break;
		}
	}
	of_node_put(parent);
	return found;
}

static int __init audit_tags(const u8 *buf, const struct lk_info *info)
{
	struct lk_tag tag;
	u32 pos = 0, i, j;
	const u8 *d;

	for (i = 0; i < info->count; i++) {
		if (pos > info->size - sizeof(tag))
			return -EINVAL;
		memcpy(&tag, buf + pos, sizeof(tag));
		if (!memchr(tag.name, 0, sizeof(tag.name)) ||
		    tag.data > info->size || tag.size > info->size - tag.data ||
		    (i + 1 < info->count && tag.next < pos + sizeof(tag))) {
			pr_err("invalid tag %u at %#x data=%#x size=%#x next=%#x\n",
			       i, pos, tag.data, tag.size, tag.next);
			return -EINVAL;
		}
		pos = tag.next;
		d = buf + tag.data;
		if (!strcmp(tag.name, "hdr_tbl_inf")) {
			pr_info("legacy modem table bytes=%u\n", tag.size);
			if (tag.size % 24 || tag.size > 4 * 24)
				return -EINVAL;
			for (j = 0; j < tag.size; j += 24, d += 24)
				pr_info("md id=%u error=%d type=%u version=%u size=%#x\n",
					d[12], (s8)d[13], d[14], d[15], get_unaligned_le32(d + 8));
		} else if (!strcmp(tag.name, "nc_smem_info_ext")) {
			if (tag.size % 16 || tag.size > 64 * 16)
				return -EINVAL;
			for (j = 0; j < tag.size; j += 16, d += 16)
				pr_info("NC id=%u ap=%#x md=%#x size=%#x\n",
					get_unaligned_le32(d + 12), get_unaligned_le32(d),
					get_unaligned_le32(d + 4), get_unaligned_le32(d + 8));
		} else if (!strcmp(tag.name, "smem_layout") && tag.size >= 36) {
			pr_info("NC base=%#llx md1_offset=%#x size=%#x total=%#x\n",
				get_unaligned_le64(d), get_unaligned_le32(d + 8),
				get_unaligned_le32(d + 12), get_unaligned_le32(d + 32));
		} else if (!strcmp(tag.name, "md1_bank4_cache_layout")) {
			if (tag.size % 24 || tag.size > 64 * 24)
				return -EINVAL;
			for (j = 0; j < tag.size; j += 24, d += 24)
				pr_info("C id=%u ap=%#llx md=%#x size=%#x\n",
					get_unaligned_le32(d + 16), get_unaligned_le64(d),
					get_unaligned_le32(d + 8), get_unaligned_le32(d + 12));
		} else if ((!strcmp(tag.name, "hdr_count") ||
			    !strcmp(tag.name, "nc_smem_info_ext_num") ||
			    !strcmp(tag.name, "md1_smem_cahce_offset") ||
			    !strcmp(tag.name, "free_in_kernel")) && tag.size == 4) {
			pr_info("%s=%#x\n", tag.name, get_unaligned_le32(d));
		}
	}
	pr_info("checked %u tag headers\n", i);
	return 0;
}

static int __init cez_md_lk_init(void)
{
	struct device_node *node;
	struct lk_info info;
	const void *prop;
	void __iomem *mapping;
	u8 *buf;
	int len, ret;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	node = of_find_node_by_path("/mddriver");
	if (!node)
		return -ENODEV;
	prop = of_get_property(node, "ccci,modem_info_v2", &len);
	if (!prop || len < sizeof(info)) {
		of_node_put(node);
		pr_err("missing LK v2 property or short header\n");
		return -EINVAL;
	}
	memcpy(&info, prop, sizeof(info));
	of_node_put(node);
	pr_info("LK v%d size=%#x tags=%d load=%#x errors=%d/%d\n", info.version,
		info.size, info.count, info.loaded, info.error, info.md1_error);
	if ((info.version != 2 && info.version != 3) ||
	    info.size < sizeof(struct lk_tag) || info.size > SZ_64K ||
	    info.count < 1 || info.count > info.size / sizeof(struct lk_tag) ||
	    !info.base || !IS_ALIGNED(info.base, PAGE_SIZE) ||
	    !tag_reservation(info.base)) {
		pr_err("invalid header or no matching no-map ccci_tag_mem\n");
		return -EINVAL;
	}
	buf = kmalloc(info.size, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;
	mapping = ioremap_wc(info.base, info.size);
	if (!mapping) {
		kfree(buf);
		return -ENOMEM;
	}
	memcpy_fromio(buf, mapping, info.size);
	iounmap(mapping);
	ret = audit_tags(buf, &info);
	kfree_sensitive(buf);
	return ret;
}
module_init(cez_md_lk_init);
static void __exit cez_md_lk_exit(void) {}
module_exit(cez_md_lk_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne read-only LK modem layout audit");
