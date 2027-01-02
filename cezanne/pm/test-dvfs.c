// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the production getter and compare it with 4.14 in normal RAM. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
struct resource { u32 start, end, flags; };
struct device_node { int unused; };
struct kernel_param { int unused; };
struct kernel_param_ops {
	int (*get)(char *, const struct kernel_param *);
	int (*set)(const char *, const struct kernel_param *);
};
#define IORESOURCE_MEM 1
#define IORESOURCE_DISABLED 2
#define IORESOURCE_UNSET 4
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
#define resource_size(r) ((r)->end - (r)->start + 1)
#define EXPORT_SYMBOL_GPL(x)
#define module_param_cb(name, ops, arg, mode) _Static_assert((mode) == 0400, "mode")
#define MODULE_PARM_DESC(a, b)
#define MODULE_LICENSE(x)
#define MODULE_DESCRIPTION(x)
#define sysfs_emit_at(buf, len, ...) snprintf(buf + len, 4096 - (len), __VA_ARGS__)

static struct device_node chosen, dvfsp, *missing;
static struct resource reg = { 0x11bc00, 0x11cfff, IORESOURCE_MEM };
static int refs, taglen, reg_error;
static bool board = true, soc = true, available = true, compatible = true;
static bool no_tag;
static int state = 1, change;
static u8 raw[1 + 301 * 4], *tag = raw + 1;

static u32 get_unaligned_le32(const u8 *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
}

static bool of_machine_is_compatible(const char *c)
{
	if (!strcmp(c, "xiaomi,cezanne"))
		return board;
	assert(!strcmp(c, "mediatek,mt6885"));
	return soc;
}

static struct device_node *of_find_node_by_path(const char *path)
{
	struct device_node *node = &chosen;

	if (strcmp(path, "/chosen")) {
		assert(!strcmp(path, "/dvfsp@0011bc00"));
		node = &dvfsp;
	}
	if (missing == node)
		return NULL;
	refs++;
	return node;
}

static void of_node_put(struct device_node *np)
{
	if (np)
		assert(refs-- == 1);
}

static bool of_device_is_available(struct device_node *np)
{
	assert(np == &dvfsp);
	return available;
}

static bool of_device_is_compatible(struct device_node *np, const char *c)
{
	assert(np == &dvfsp && !strcmp(c, "mediatek,mt6885-dvfsp"));
	return compatible;
}

static int of_address_to_resource(struct device_node *np, int i, struct resource *r)
{
	assert(np == &dvfsp && i == 1);
	*r = reg;
	return reg_error;
}

static int of_property_read_u32(struct device_node *np, const char *name, u32 *v)
{
	assert(np == &dvfsp);
	assert(!strcmp(name, "state") || !strcmp(name, "change_flag"));
	int n = !strcmp(name, "state") ? state : change;
	if (n < 0)
		return -EINVAL;
	*v = n;
	return 0;
}

static const void *of_get_property(struct device_node *np, const char *key, int *len)
{
	assert(np == &chosen && !strcmp(key, "atag,devinfo"));
	if (no_tag)
		return NULL;
	*len = taglen;
	return tag;
}

#include "j10-dvfs.c"

/* Compile the actual stock function with only its map and log calls stubbed. */
#define CCI_MAP_TBL_SUPPORT 1
#define IMAX_EN_RATIO_TBL_NUM 2
#define NR_CCI_TBL 2
#define DBG_REPO_TBL_S 0x10
#define DBG_REPO_CCI_TBL_S 0xfa0
#define PVT_TBL_SIZE (0x250 - DBG_REPO_TBL_S)
#define PVT_CCI_TBL_SIZE (0x119c - DBG_REPO_CCI_TBL_S)
#define tag_pr_info(...)
#define cpufreq_ver(...)
#define mb()
#define memset_io memset
static u32 stock_pvt[144], *recordRef, *recordTbl;
static u8 stock_cci[512], *record_CCI_Ref, *record_CCI_Tbl;
static void *ioremap_nocache(unsigned int offset, unsigned int size)
{
	if (offset == 0x10) {
		assert(size == sizeof(stock_pvt));
		return stock_pvt;
	}
	/* Stock requests 508 bytes but writes 512. Provide the full region. */
	assert(offset == 0xfa0 && size == 508);
	return stock_cci;
}
static int turbo_flag;
static u32 get_devinfo_with_index(unsigned int idx)
{
	assert(idx == 7);
	return get_unaligned_le32(tag + 4 * (1 + idx));
}
struct mt_cpu_dvfs { unsigned int nr_opp_tbl; const u32 *khz; };
#define cpu_dvfs_get_freq_by_idx(p, i) ((p)->khz[i])
#include "stock-dvfs.h"

static struct j10_dvfs_tables tables;
#include "test-dvfs-rx.h"
static void reject(void)
{
	static const struct j10_dvfs_tables empty;

	memset(&tables, 0xff, sizeof(tables));
	assert(j10_dvfs_prepare(&tables) < 0);
	assert(!refs && !memcmp(&tables, &empty, sizeof(empty)));
}

static void test_plan(void)
{
	const struct j10_rails a = {
		{ 1, 1, 650000 }, { 1, 1, 750000 },
		{ 1, 1, 1000000 }, { 1, 1, 1000000 },
	};
	struct j10_rails b = a;
	struct j10_v1_plan plan, invalid;
	const struct cdvfs_data expected[] = {
		{ .cmd = IPI_DVFS_INIT_PTBL },
		{ IPI_INIT_VOLT_SETTING, .u.set_fv.arg = { MT_CPU_DVFS_LL, 100000, 100000 } },
		{ IPI_INIT_VOLT_SETTING, .u.set_fv.arg = { MT_CPU_DVFS_L, 65000, 75000 } },
		{ IPI_INIT_VOLT_SETTING, .u.set_fv.arg = { MT_CPU_DVFS_CCI, 100000, 100000 } },
		{ IPI_DVFS_INIT, .u.set_fv.arg = { CPU_LEVEL_2 } },
	};
	unsigned int ok = 0;

	assert(sizeof(plan) == sizeof(expected));
	assert(sizeof(expected[0]) == PIN_S_MSG_SIZE_CPU_DVFS * sizeof(u32));
	assert(!j10_dvfs_v1_plan(&a, &b, &plan));
	assert(!memcmp(&plan, expected, sizeof(plan)));
	memset(&invalid, 0xff, sizeof(invalid));
	assert(j10_dvfs_v1_plan(&a, &b, NULL) == -EINVAL);
	assert(j10_dvfs_v1_plan(NULL, &b, &plan) == -EINVAL);
	assert(j10_dvfs_v1_plan(&a, NULL, &plan) == -EINVAL);
	assert(j10_dvfs_v1_plan(&a, &a, &plan) == -EINVAL);
	board = false;
	assert(j10_dvfs_v1_plan(&a, &b, &plan) == -ENODEV);
	board = true;
	no_tag = true;
	assert(j10_dvfs_v1_plan(&a, &b, &plan) == -EINVAL);
	no_tag = false;
	assert(!memcmp(&plan, &invalid, sizeof(plan)));
#define BAD(field, value, error) do { \
	b = a; b.field = (value); \
	assert(j10_dvfs_v1_plan(&a, &b, &plan) == -(error)); \
	assert(j10_dvfs_v1_plan(&b, &a, &plan) == -(error)); \
	assert(!memcmp(&plan, &invalid, sizeof(plan))); \
} while (0)
	BAD(proc1.enabled, -EIO, ENODATA);
	BAD(sram1.on, 0, ENODATA);
	BAD(sram2.uv, -EIO, ENODATA);
	BAD(proc2.uv, 0, ENODATA);
	BAD(proc1.uv, 656250, EAGAIN);
#undef BAD
	for (int p = 0; p <= 1200000; p += 6250) {
		for (int s = 0; s <= 1200000; s += 6250) {
			struct j10_rails x = a;
			bool good = p >= MIN_VPROC_VOLT * 10 && p <= MAX_VPROC_VOLT * 10 &&
				s >= p && s <= MAX_VSRAM_VOLT * 10 &&
				s - p <= MAX_DIFF_VSRAM_VPROC * 10;
			x.proc1.uv = p;
			x.sram1.uv = s;
			b = x;
			assert((j10_dvfs_v1_plan(&x, &b, &plan) == 0) == good);
			if (!good) {
				assert(!memcmp(&plan, &invalid, sizeof(plan)));
				continue;
			}
			assert(plan.voltage[1][2] == (u32)p / 10);
			assert(plan.voltage[1][3] == (u32)s / 10);
			++ok;
		}
	}
	b = a;
	b.proc2.uv--;
	struct j10_rails c = b;
	assert(j10_dvfs_v1_plan(&b, &c, &plan) == -ERANGE);
	assert(ok && !refs);
	printf("PASS v1 command layout and 37249 rail pairs, %u admissible measurements\n", ok);
}

static void test_ring(void)
{
	u32 packet[PIN_R_MSG_SIZE_CPU_DVFS] = { 0 };
	const u32 stride = ENTRY_EACH_LOG * sizeof(u32);

	assert(OFFS_LOG_E <= OFFS_CCI_TBL_S);
	assert(j10_dvfs_v1_log_count(NULL, 4) == -EINVAL);
	assert(j10_dvfs_v1_log_count(packet, 3) == -EINVAL);
	assert(j10_dvfs_v1_log_count(packet, 5) == -EINVAL);
	for (int i = 0; i < DVFS_LOG_NUM; ++i) {
		for (int n = 0; n < DVFS_LOG_NUM; ++n) {
			packet[0] = OFFS_LOG_S + i * stride;
			packet[1] = OFFS_LOG_S + (i + n) % DVFS_LOG_NUM * stride;
			assert(j10_dvfs_v1_log_count(packet, ARRAY_SIZE(packet)) ==
			       (n <= MAX_LOG_FETCH ? n : -EOVERFLOW));
		}
	}
	for (int i = 0; i < 2; ++i) {
		packet[!i] = OFFS_LOG_S;
		for (u32 pos = 0; pos < 0x1400; ++pos) {
			packet[i] = pos;
			if (pos < OFFS_LOG_S || pos >= OFFS_LOG_E ||
			    (pos - OFFS_LOG_S) % stride)
				assert(j10_dvfs_v1_log_count(packet, 4) == -EPROTO);
		}
		packet[i] = UINT32_MAX;
		assert(j10_dvfs_v1_log_count(packet, 4) == -EPROTO);
	}
	puts("PASS v1 RX offsets, wrap and fetch bounds for all 22500 ring spans");
}

int main(int argc, char **argv)
{
	char buf[4096];
	unsigned int i, d, n = 0;
	int original;

	assert(argc == 3);
	unsigned int words = strtoul(argv[1], NULL, 10);
	unsigned int bin = strtoul(argv[2], NULL, 10);
	assert(words == 220 && bin == 0x10);
	tag[0] = words;
	tag[32] = bin;
	tag[34] = 8;
	taglen = (1 + words) * 4;
	assert(_mt_cpufreq_get_cpu_level() == CPU_LEVEL_2);
	test_plan();
	test_ring();
	assert(j10_profile_ops.set("1", NULL) == -EPERM);
	assert(j10_dvfs_prepare(NULL) == -EINVAL);
#define REJECT(flag) do { flag = false; reject(); flag = true; } while (0)
	REJECT(board);
	REJECT(soc);
	REJECT(available);
	REJECT(compatible);
	missing = &dvfsp;
	reject();
	missing = &chosen;
	reject();
	missing = NULL;
	no_tag = true;
	reject();
	no_tag = false;
	reg_error = -ENOENT;
	reject();
	reg_error = 0;
	reg.start += 4;
	reg.end += 4;
	reject();
	reg.start -= 4;
	reject();
	reg.end -= 4;
	for (i = 0; i < 8; ++i) {
		reg.flags = i;
		if (i != IORESOURCE_MEM)
			reject();
	}
	reg.flags = IORESOURCE_MEM;
	for (int v = -1; v <= 2; ++v) {
		if (v != 1) {
			state = v;
			reject();
			state = 1;
		}
		if (v) {
			change = v;
			reject();
			change = 0;
		}
	}
	original = taglen;
	for (taglen = -1; taglen <= 1204; ++taglen)
		if (taglen != original)
			reject();
	taglen = original;
	tag[3] = 0x80;
	reject();
	tag[3] = 0;
	for (i = 0; i < 256; ++i) {
		tag[32] = i;
		if (i != bin)
			reject();
	}
	tag[32] = bin;
	assert(!j10_dvfs_prepare(&tables));
	assert(!refs);
	memset(stock_pvt, 0xcc, sizeof(stock_pvt));
	memset(stock_cci, 0xcc, sizeof(stock_cci));
	cpuhvfs_pvt_tbl_create();
	assert(sizeof(tables.pvt) == sizeof(stock_pvt));
	assert(sizeof(tables.cci) == sizeof(stock_cci));
	assert(!memcmp(tables.pvt, stock_pvt, sizeof(stock_pvt)));
	test_rx();
	assert(!memcmp(tables.cci, stock_cci, sizeof(stock_cci)));
	assert(j10_profile_ops.get(buf, NULL) > 0 && !refs);
	assert(strstr(buf, "LL 2000000 ") && strstr(buf, "L 2600000 ") &&
	       strstr(buf, "CCI 1540000 ") && strstr(buf, " 520000\n"));
	assert(j10_dvfs_index(NULL, 0, 1) == -EINVAL);
	assert(j10_dvfs_index(&tables, 0, 0) == -EINVAL);
	assert(j10_dvfs_index(&tables, 2, 1) == -EINVAL);
	for (d = 0; d < 3; ++d) {
		struct mt_cpu_dvfs p = { 16, stock_khz[d] };

		for (i = 0; i < 16; ++i) {
			assert((tables.pvt[d][i] & 0xffff) * 1000 == p.khz[i]);
			assert((tables.pvt[d][i] >> 16) * 625 == stock_10uv[d][i]);
			if (i)
				assert(p.khz[i] < p.khz[i - 1]);
		}
		if (d == 2)
			break;
		for (i = 1; i <= p.khz[0]; ++i) {
			assert(j10_dvfs_index(&tables, d, i) ==
			       _search_available_freq_idx(&p, i, CPUFREQ_RELATION_L));
			++n;
		}
		assert(j10_dvfs_index(&tables, d, i) == -ERANGE);
		assert(j10_dvfs_index(&tables, d, UINT32_MAX) == -ERANGE);
	}
	printf("PASS MT6885T bin, DT guards, 576 PVT + 512 CCI bytes, 48 OPPs, %u index comparisons\n", n);
	return 0;
}
