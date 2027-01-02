/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_MAILBOX_H
#define J10_MAILBOX_H

#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_address.h>

struct j10_box {
	void __iomem *data, *status, *set;
};

static inline void j10_unmap_box(struct j10_box *box)
{
	if (box->set)
		iounmap(box->set);
	if (box->status)
		iounmap(box->status);
	if (box->data)
		iounmap(box->data);
	*box = (struct j10_box){};
}

static inline int j10_map_reg(struct device_node *np, unsigned int index,
			      const char *reg, u32 addr, u32 len, void __iomem **out)
{
	struct resource res;
	int idx;
	char name[24];

	snprintf(name, sizeof(name), "mbox%u_%s", index, reg);
	idx = of_property_match_string(np, "reg-names", name);
	if (idx < 0 || of_address_to_resource(np, idx, &res) ||
	    res.start != addr || resource_size(&res) != len)
		return -ENODEV;
	*out = ioremap(addr, len);
	return *out ? 0 : -ENOMEM;
}

/* Only the power/IRQ owner may consume and acknowledge received pins. */
static inline int j10_map_box(struct device_node *np, unsigned int idx, struct j10_box *box,
			      bool scp)
{
	u32 base = scp ? 0x107fb000 : 0x10806000 + idx * 0x1000;
	bool receiver = idx & 1;
	int ret;

	ret = j10_map_reg(np, idx, "base", base, 256, &box->data);
	if (!ret && !receiver)
		ret = j10_map_reg(np, idx, "set", base + 0x100, 4, &box->set);
	if (!ret && scp)
		ret = j10_map_reg(np, idx, "clr", base + 0x10c, 4, &box->status);
	if (!ret && !scp)
		ret = j10_map_reg(np, idx, receiver ? "recv" : "send",
				  base + (receiver ? 0x108 : 0x104), 4, &box->status);
	if (ret)
		j10_unmap_box(box);
	return ret;
}

/* Firmware requires 32-bit MMIO even if a payload is not word aligned. */
static inline void j10_write_words(void __iomem *dst, const void *src, size_t bytes)
{
	size_t pos;
	u32 val;

	for (pos = 0; pos < bytes; pos += sizeof(val)) {
		memcpy(&val, src + pos, sizeof(val));
		writel_relaxed(val, dst + pos);
	}
	wmb();
}

static inline void j10_read_words(void *dst, const void __iomem *src, size_t bytes)
{
	size_t pos;
	u32 val;

	for (pos = 0; pos < bytes; pos += sizeof(val)) {
		val = readl(src + pos);
		memcpy(dst + pos, &val, sizeof(val));
	}
}
#endif
