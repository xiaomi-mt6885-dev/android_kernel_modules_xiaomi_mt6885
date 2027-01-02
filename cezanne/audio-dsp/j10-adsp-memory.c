// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 J10 dynamic no-map allocation, in adsp_reserved_mem.c ABI order. */
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/sizes.h>
#include "adsp_reserved_mem.h"
#include "j10-layout.h"

struct j10_mem {
	const char *name;
	size_t bytes;
	size_t offset;
};

static struct j10_mem blocks[] = {
	[ADSP_A_IPI_DMA_MEM_ID] = { "adsp-rsv-ipidma-a", SZ_1M },
	[ADSP_B_IPI_DMA_MEM_ID] = { "adsp-rsv-ipidma-b", SZ_1M },
	[ADSP_A_LOGGER_MEM_ID] = { "adsp-rsv-logger-a", SZ_512K },
	[ADSP_B_LOGGER_MEM_ID] = { "adsp-rsv-logger-b", SZ_512K },
	[ADSP_C2C_MEM_ID] = { "adsp-rsv-c2c", SZ_256K },
	[ADSP_A_DEBUG_DUMP_MEM_ID] = { "adsp-rsv-dbg-dump-a", SZ_512K },
	[ADSP_B_DEBUG_DUMP_MEM_ID] = { "adsp-rsv-dbg-dump-b", SZ_512K },
	[ADSP_A_CORE_DUMP_MEM_ID] = { "adsp-rsv-core-dump-a", SZ_1K },
	[ADSP_B_CORE_DUMP_MEM_ID] = { "adsp-rsv-core-dump-b", SZ_1K },
	[ADSP_AUDIO_COMMON_MEM_ID] = { "adsp-rsv-audio", 0x5c0000 },
};
static_assert(ARRAY_SIZE(blocks) == ADSP_NUMS_MEM_ID);

static phys_addr_t base;
static void __iomem *mapping;

phys_addr_t adsp_get_reserve_mem_phys(enum adsp_reserve_mem_id_t id)
{
	return (unsigned int)id < ADSP_NUMS_MEM_ID ? base + blocks[id].offset : 0;
}
EXPORT_SYMBOL_GPL(adsp_get_reserve_mem_phys);

void *adsp_get_reserve_mem_virt(enum adsp_reserve_mem_id_t id)
{
	return (unsigned int)id < ADSP_NUMS_MEM_ID ?
		(__force void *)(mapping + blocks[id].offset) : NULL;
}
EXPORT_SYMBOL_GPL(adsp_get_reserve_mem_virt);

size_t adsp_get_reserve_mem_size(enum adsp_reserve_mem_id_t id)
{
	return (unsigned int)id < ADSP_NUMS_MEM_ID ? blocks[id].bytes : 0;
}
EXPORT_SYMBOL_GPL(adsp_get_reserve_mem_size);

static int __init j10_adsp_mem_init(void)
{
	struct device_node *mem __free(device_node) =
		of_find_node_by_path("/reserved-memory/reserve-memory-adsp_share");
	struct device_node *common __free(device_node) =
		of_find_node_by_path("/adsp_common@10800000");
	struct reserved_mem *rmem;
	size_t offset = 0;
	unsigned int i;
	u32 size, audio;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885") ||
	    !mem || !common || !of_device_is_available(mem) ||
	    !of_device_is_available(common) ||
	    !of_device_is_compatible(mem, "mediatek,reserve-memory-adsp_share") ||
	    !of_device_is_compatible(common, "mediatek,adsp_common") ||
	    !of_property_read_bool(mem, "no-map") ||
	    of_property_read_bool(mem, "reusable"))
		return -ENODEV;
	rmem = of_reserved_mem_lookup(mem);
	if (!rmem)
		return -ENODEV;
	if (of_property_read_u32(common, "adsp-rsv-audio", &audio))
		return -EINVAL;
	ret = j10_adsp_layout(rmem->base, rmem->size, audio);
	if (ret)
		return ret;
	blocks[ADSP_AUDIO_COMMON_MEM_ID].bytes = audio;
	for (i = 0; i < ADSP_NUMS_MEM_ID; i++) {
		if (of_property_read_u32(common, blocks[i].name, &size) ||
		    size != blocks[i].bytes || size > rmem->size - offset)
			return -EINVAL;
		blocks[i].offset = offset;
		offset += size;
	}
	/* Do not clear bootloader data, touch TCM, or change EMI protection. */
	mapping = ioremap_wc(rmem->base, rmem->size);
	if (!mapping)
		return -ENOMEM;
	base = rmem->base;
	pr_info("j10-adsp: %u shared blocks, %#zx bytes of %#llx\n",
		ADSP_NUMS_MEM_ID, offset, (unsigned long long)rmem->size);
	return 0;
}

static void __exit j10_adsp_mem_exit(void)
{
	iounmap(mapping);
}
module_init(j10_adsp_mem_init);
module_exit(j10_adsp_mem_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 HiFi3 shared memory");
