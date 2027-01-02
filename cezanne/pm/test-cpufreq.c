// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the actual sysfs reader against simulated DT and MMIO. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t resource_size_t;
struct resource { resource_size_t start, end; unsigned flags; };
struct device_node {
	const char *path, *compat;
	struct resource reg;
};
struct kernel_param { int unused; };
struct kernel_param_ops {
	int (*get)(char *, const struct kernel_param *);
	int (*set)(const char *, const struct kernel_param *);
};

#define __iomem
#define IORESOURCE_MEM 1
#define IORESOURCE_UNSET 2
#define IORESOURCE_DISABLED 4
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
#define resource_size(r) ((r)->end - (r)->start + 1)
#define module_param_cb(name, ops, arg, mode) _Static_assert((mode) == 0400, "mode")
#define MODULE_PARM_DESC(a, b)
#define MODULE_LICENSE(x)
#define MODULE_DESCRIPTION(x)
#define sysfs_emit_at(buf, len, ...) snprintf(buf + len, 4096 - (len), __VA_ARGS__)

static struct device_node nodes[] = {
	{ "/apmixed@1000c000", "mediatek,apmixed", { 0x1000c000, 0x1000cdff, 1 } },
	{ "/mcucfg@0c530000", "mediatek,mcucfg", { 0xc530000, 0xc53ffff, 1 } },
};
static struct device_node *missing, *disabled, *bad_reg;
static bool board = true, soc = true;
static unsigned int refs, maps, reads, fail_map, race;
static u32 ap[0x54 / 4], cfg[0x44 / 4];

static bool of_machine_is_compatible(const char *c)
{
	if (!strcmp(c, "xiaomi,cezanne"))
		return board;
	assert(!strcmp(c, "mediatek,mt6885"));
	return soc;
}

static struct device_node *of_find_node_by_path(const char *path)
{
	for (unsigned int i = 0; i < ARRAY_SIZE(nodes); i++) {
		if (strcmp(path, nodes[i].path) || missing == &nodes[i])
			continue;
		refs++;
		return &nodes[i];
	}
	return NULL;
}

static bool of_device_is_available(struct device_node *n)
{
	return n && n != disabled;
}

static bool of_device_is_compatible(struct device_node *n, const char *c)
{
	return !strcmp(n->compat, c);
}

static int of_address_to_resource(struct device_node *n, int i, struct resource *r)
{
	assert(i == 0);
	if (bad_reg == n)
		return -ENOENT;
	*r = n->reg;
	return 0;
}

static void of_node_put(struct device_node *n)
{
	if (n)
		assert(refs--);
}

static void *ioremap(resource_size_t start, size_t size)
{
	assert(!refs && maps < 2);
	if (!maps)
		assert(start == 0x1000c20c && size == sizeof(ap));
	else
		assert(start == 0xc53a2a0 && size == sizeof(cfg));
	if (fail_map == maps + 1)
		return NULL;
	return maps++ ? cfg : ap;
}

static void iounmap(void *p)
{
	assert(maps && p == (maps == 2 ? cfg : ap));
	maps--;
}

static u32 readl(void *p)
{
	assert(maps == 2);
	assert(p == &ap[0] || p == &ap[4] || p == &ap[20] ||
	       p == &cfg[0] || p == &cfg[1] || p == &cfg[16]);
	return *(u32 *)p ^ (++reads == race);
}

#include "stock-freq.h"
#include "j10-cpufreq-status.c"

static char buf[4096];

static void check(int err, unsigned int n)
{
	int rc;

	reads = 0;
	memset(buf, 0, sizeof(buf));
	rc = j10_snapshot_ops.get(buf, NULL);
	assert(rc == (err ? err : (int)strlen(buf)));
	assert(reads == n && !maps && !refs);
}

int main(void)
{
	unsigned int i, div, mux, post, n = 0;

	assert(j10_snapshot_ops.set("1", NULL) == -EPERM);
	board = false;
	check(-ENODEV, 0);
	board = true;
	soc = false;
	check(-ENODEV, 0);
	soc = true;
	for (i = 0; i < ARRAY_SIZE(nodes); i++) {
		struct device_node *p = &nodes[i];
		struct device_node orig = *p;

		missing = p;
		check(-ENODEV, 0);
		missing = NULL;
		disabled = p;
		check(-ENODEV, 0);
		disabled = NULL;
		bad_reg = p;
		check(-ENOENT, 0);
		bad_reg = NULL;
		p->compat = "wrong";
		check(-ENODEV, 0);
		p->compat = orig.compat;
		p->reg.start += 4;
		p->reg.end += 4;
		check(-EINVAL, 0);
		p->reg.start -= 4;
		check(-EINVAL, 0);
		p->reg.end -= 4;
		for (unsigned int f = 0; f <= 7; f++) {
			if (f == IORESOURCE_MEM)
				continue;
			p->reg.flags = f;
			check(-EINVAL, 0);
		}
		*p = orig;
	}
	for (fail_map = 1; fail_map <= 2; fail_map++)
		check(-ENOMEM, 0);
	fail_map = 0;

	ap[0] = 76U << 14;
	ap[4] = 90U << 14;
	ap[20] = (1U << 24) | (82U << 14);
	cfg[0] = cfg[1] = cfg[16] = (8U << 17) | (1U << 9);
	check(0, 12);
	assert(!strcmp(buf, "LL con1=00130000 div=00100200 khz=1976000\n"
			    "L con1=00168000 div=00100200 khz=2340000\n"
			    "CCI con1=01148000 div=00100200 khz=1066000\n"));
	race = 3;
	check(0, 11);
	assert(strstr(buf, "LL changing\n"));
	race = 8;
	check(0, 12);
	assert(strstr(buf, "L changing\n"));
	race = 0;
	cfg[16] = 0;
	check(0, 12);
	assert(strstr(buf, "khz=unknown\n"));
	assert(j10_rate_khz(0, cfg[0]) == -ERANGE);

	for (div = 0; div < 32; div++)
	for (mux = 0; mux < 4; mux++)
	for (post = 0; post < 8; post++)
	for (i = 0; i < 256; i++) {
		u32 word = (post << 24) | (i * 16448U + 63);
		u32 divider = (div << 17) | (mux << 9);
		int rate = j10_rate_khz(word, divider);
		bool known = (div >= 8 && div <= 11) ||
			     (div >= 16 && div <= 20) || (div >= 24 && div <= 29);

		if (known && mux == 1 && post <= 4 && _cpu_freq_calc(word, div)) {
			assert(rate == (int)_cpu_freq_calc(word, div));
			n++;
		} else {
			assert(rate < 0);
		}
	}
	assert(n == 15 * 5 * 255);
	printf("PASS clock resource guards, faults, read limits and %u stock rate comparisons\n", n);
}
