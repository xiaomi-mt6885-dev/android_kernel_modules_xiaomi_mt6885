// SPDX-License-Identifier: GPL-2.0-only
/* Dynamic reserved-memory handoff for the MT6885 v02 SCP and Nanohub. */
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/sizes.h>
#include "j10-scp-memory.h"
#include "j10-scp-share.h"

struct scp_reserve_mblock {
	enum scp_reserve_mem_id_t num;
	phys_addr_t start_phys;
	phys_addr_t start_virt;
	phys_addr_t size;
};

/* Take sizes directly from the J10 firmware ABI. */
#include "scp_reservedmem_define.h"

static void __iomem *scp_share;

phys_addr_t scp_get_reserve_mem_phys(enum scp_reserve_mem_id_t id)
{
	return (unsigned int)id < NUMS_MEM_ID ?
		scp_reserve_mblock[id].start_phys : 0;
}
EXPORT_SYMBOL_GPL(scp_get_reserve_mem_phys);

/* The stock consumer expects this virtual address encoded in phys_addr_t. */
phys_addr_t scp_get_reserve_mem_virt(enum scp_reserve_mem_id_t id)
{
	return (unsigned int)id < NUMS_MEM_ID ?
		scp_reserve_mblock[id].start_virt : 0;
}
EXPORT_SYMBOL_GPL(scp_get_reserve_mem_virt);

phys_addr_t scp_get_reserve_mem_size(enum scp_reserve_mem_id_t id)
{
	return (unsigned int)id < NUMS_MEM_ID ?
		scp_reserve_mblock[id].size : 0;
}
EXPORT_SYMBOL_GPL(scp_get_reserve_mem_size);

static int __init j10_scp_mem_init(void)
{
	int ret;
	struct reserved_mem *rmem;
	phys_addr_t offset = 0;
	unsigned int i;

	BUILD_BUG_ON(ARRAY_SIZE(scp_reserve_mblock) != NUMS_MEM_ID);
	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;

	ret = j10_scp_share(&rmem);
	if (ret)
		return ret;

	for (i = 0; i < NUMS_MEM_ID; i++) {
		const struct scp_reserve_mblock *block = &scp_reserve_mblock[i];

		if (block->num != i || !block->size ||
		    block->size > rmem->size - offset)
			return -EINVAL;
		offset += block->size;
	}

	scp_share = ioremap_wc(rmem->base, rmem->size);
	if (!scp_share)
		return -ENOMEM;
	offset = 0;
	for (i = 0; i < NUMS_MEM_ID; i++) {
		struct scp_reserve_mblock *block = &scp_reserve_mblock[i];

		block->start_phys = rmem->base + offset;
		block->start_virt = (uintptr_t)(scp_share + offset);
		offset += block->size;
	}
	pr_info("j10-scp: mapped %u shared regions, sensor FIFO offset %#llx size %#llx\n",
		(unsigned int)NUMS_MEM_ID,
		(unsigned long long)(scp_get_reserve_mem_phys(SENS_MEM_ID) - rmem->base),
		(unsigned long long)scp_get_reserve_mem_size(SENS_MEM_ID));
	return 0;
}

static void __exit j10_scp_mem_exit(void)
{
	iounmap(scp_share);
}
module_init(j10_scp_mem_init);
module_exit(j10_scp_mem_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 SCP shared-memory provider");
