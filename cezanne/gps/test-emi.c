// SPDX-License-Identifier: GPL-2.0-only
/* Exercise J10 GPS memory selection and address translation without hardware. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SZ_1M (1u << 20)
#define IS_ALIGNED(v, a) (((v) & ((a) - 1)) == 0)
#define GPS_DL_CONN_EMI_MERGED 0
#define GDL_LOGI_INI(...) ((void)0)
#define GDL_LOGE(...) ((void)0)
#define GDL_LOGXD_DRW(...) ((void)0)
struct device_node { int refs; };
static struct device_node gps, pool, other;
struct device { struct device_node *of_node; };
struct reserved_mem { uint64_t base, size; };
static struct reserved_mem region;
static uint64_t gGpsRsvMemPhyBase, gGpsRsvMemSize;
static int gps_not_allocate_emi_from_lk2;
enum fault { GOOD, LK_ADDR, LK_SIZE, EMPTY, EXTRA, UNRESOLVED, WRONG_POOL,
	MISSING_POOL, DISABLED, WRONG_TYPE, STATIC, REUSABLE, MAPPED, NO_REGION };
static enum fault fault;

static bool of_property_present(struct device_node *np, const char *name)
{
	if (np == &gps)
		return (!strcmp(name, "emi-addr") && fault == LK_ADDR) ||
		       (!strcmp(name, "emi-size") && fault == LK_SIZE);
	assert(np == &pool);
	return (!strcmp(name, "no-map") && fault != MAPPED) ||
	       (!strcmp(name, "reg") && fault == STATIC) ||
	       (!strcmp(name, "reusable") && fault == REUSABLE);
}
static int of_property_count_u32_elems(struct device_node *np, const char *name)
{
	assert(np == &gps && !strcmp(name, "memory-region"));
	return fault == EMPTY ? -EINVAL : fault == EXTRA ? 2 : 1;
}
static struct device_node *of_parse_phandle(struct device_node *np, const char *name, int i)
{
	assert(np == &gps && !strcmp(name, "memory-region") && !i);
	if (fault == UNRESOLVED)
		return NULL;
	np = fault == WRONG_POOL ? &other : &pool;
	np->refs++;
	return np;
}
static struct device_node *of_find_node_by_path(const char *path)
{
	assert(!strcmp(path, "/reserved-memory/gps-reserve-memory"));
	if (fault == MISSING_POOL)
		return NULL;
	pool.refs++;
	return &pool;
}
static void of_node_put(struct device_node *np)
{
	if (np)
		assert(--np->refs >= 0);
}
static bool of_device_is_available(struct device_node *np)
{
	assert(np == &pool && np->refs);
	return fault != DISABLED;
}
static bool of_device_is_compatible(struct device_node *np, const char *compat)
{
	assert(np == &pool && np->refs && !strcmp(compat, "mediatek,gps-reserve-memory"));
	return fault != WRONG_TYPE;
}
static struct reserved_mem *of_reserved_mem_lookup(struct device_node *np)
{
	assert(np == &pool && np->refs);
	return fault == NO_REGION ? NULL : &region;
}

struct gps_dl_iomem_addr_map_entry {
	void *host_virt_addr;
	unsigned int host_phys_addr, length;
};
static struct gps_dl_iomem_addr_map_entry g_gps_dl_iomem_arrary[3], g_gps_dl_res_emi;
static struct remap { unsigned int gps_emi_phy_remap_base; } ctx;
static struct remap *gps_dl_remap_ctx_get(void) { return &ctx; }
static bool gps_dl_reserved_mem_is_ready(void) { return !!g_gps_dl_res_emi.host_virt_addr; }
enum GDL_RET_STATUS { GDL_OKAY, GDL_FAIL };
enum gps_dl_hal_dma_ch_index { GPS_DL_DMA_LINK0_A2D, GPS_DL_DMA_LINK0_D2A,
	GPS_DL_DMA_LINK1_A2D, GPS_DL_DMA_LINK1_D2A };
struct gdl_hw_dma_transfer {
	unsigned int buf_start_addr, transfer_start_addr, len_to_wrap, transfer_max_len;
};
static unsigned int writes[6], count;
static bool gps_dl_is_1byte_mode(void) { return false; }
#define GDL_HW_WR_GPS_REG(reg, val) (writes[count++] = (val))
#define GDL_HW_SET_GPS_ENTRY(reg, val) (writes[count++] = (val))
#include "emi.h"

static int md_status(unsigned int cmd)
{
	int retval = 0;
	switch (cmd) {
#include "md-status.h"
	}
	return retval;
}

static void check_region(uint64_t base, uint64_t size, int expected)
{
	struct device dev = { &gps };

	gGpsRsvMemPhyBase = gGpsRsvMemSize = gps_not_allocate_emi_from_lk2 = 0;
	region = (struct reserved_mem){ base, size };
	assert(gps_dl_get_reserved_memory(&dev) == expected);
	assert(!pool.refs && !other.refs && !gps.refs);
	assert(gGpsRsvMemPhyBase == (expected ? 0 : base));
	assert(gGpsRsvMemSize == (expected ? 0 : size));
	assert(gps_not_allocate_emi_from_lk2 == !expected);
}

static void check_dma(unsigned int base)
{
	const unsigned int offsets[] = { 0x51000, 0x57000, 0x54000, 0x5a000 };
	unsigned int bus, off;

	check_region(base, SZ_1M, 0);
	ctx.gps_emi_phy_remap_base = base;
	g_gps_dl_res_emi = (struct gps_dl_iomem_addr_map_entry){ NULL, base, SZ_1M };
	assert(gps_dl_emi_remap_phy_to_bus_addr(base, &bus) == GDL_FAIL && !bus);
	assert(!gps_dl_match_major_iomem(0x74000000, &off));
	g_gps_dl_res_emi.host_virt_addr = &region;
	assert(gps_dl_emi_remap_phy_to_bus_addr(base, &bus) == GDL_OKAY && bus == 0x78000000);
	assert(gps_dl_emi_remap_phy_to_bus_addr(base + SZ_1M - 1, &bus) == GDL_OKAY && bus == 0x780fffff);
	assert(gps_dl_emi_remap_phy_to_bus_addr(base - 1, &bus) == GDL_FAIL && !bus);
	assert(gps_dl_emi_remap_phy_to_bus_addr(base + SZ_1M, &bus) == GDL_FAIL && !bus);
	assert(gps_dl_match_major_iomem(0x740fffff, &off) == &g_gps_dl_res_emi && off == SZ_1M - 1);
	assert(!gps_dl_match_major_iomem(0x74100000, &off));
	for (unsigned int ch = 0; ch < 4; ch++) {
		unsigned int start = base + offsets[ch];
		struct gdl_hw_dma_transfer tr = { start, start + 4, 2047, 1 };

		count = 0;
		gps_dl_hw_dep_set_dma_start(ch, &tr);
		assert(count == 6 && writes[1] == 0x78000004 + offsets[ch]);
		assert(writes[2] == 0x78000000 + offsets[ch] && writes[5] == 1);
		count = 0;
		tr.buf_start_addr = base - 1;
		gps_dl_hw_dep_set_dma_start(ch, &tr);
		assert(!count);
		tr.buf_start_addr = start;
		tr.transfer_start_addr = base + SZ_1M;
		gps_dl_hw_dep_set_dma_start(ch, &tr);
		assert(!count);
	}
	ctx.gps_emi_phy_remap_base = base - 0x10000;
	assert(gps_dl_emi_remap_phy_to_bus_addr(base, &bus) == GDL_FAIL && !bus);
}

int main(void)
{
	assert(md_status(21) == -EFAULT);
	for (fault = LK_ADDR; fault <= NO_REGION; fault++)
		check_region(0x40000000, SZ_1M, -EINVAL);
	fault = GOOD;
	check_region(0x40000000, SZ_1M - 1, -ERANGE);
	check_region(0x40000000, SZ_1M + 1, -ERANGE);
	check_region(0x40000001, SZ_1M, -ERANGE);
	check_region(0x3ff00000, SZ_1M, -ERANGE);
	check_region(0xc0000000, SZ_1M, -ERANGE);
	check_region(0x140000000ULL, SZ_1M, -ERANGE);
	check_dma(0x40000000);
	check_dma(0xbfd00000);
	check_dma(0xbff00000);
	puts("PASS J10 GPS pool, remap bounds, four DMA channels, rejected writes and ioctl 21");
	return 0;
}
