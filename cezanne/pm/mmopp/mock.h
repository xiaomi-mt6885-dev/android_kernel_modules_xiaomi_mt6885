/* SPDX-License-Identifier: GPL-2.0-only */
/* Host-only stand-ins. OF properties come from the actual candidate DT. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libfdt.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*a))
#define __init
#undef static_assert
#define static_assert(cond) _Static_assert(cond, #cond)
#define MODULE_LICENSE(x)
#define MODULE_DESCRIPTION(x)
#define EXPORT_SYMBOL_GPL(x)
#define module_init(x)
#define module_exit(x)
#define pr_info(...) ((void)0)
#define IS_ERR(x) ((intptr_t)(x) < 0)
#define PTR_ERR(x) ((int)(intptr_t)(x))
#define PLATFORM_DEVID_NONE (-1)

static unsigned char dt[1024 * 1024] __attribute__((aligned(8)));
static unsigned char live[sizeof(dt)] __attribute__((aligned(8)));
static void load_dtb(const char *path, void *dest)
{
	FILE *f = fopen(path, "rb");
	assert(f);
	size_t len = fread(dest, 1, sizeof(dt), f);
	assert(feof(f) && !fdt_check_header(dest) && fdt_totalsize(dest) == len);
	fclose(f);
}

struct device_node {
	int id;
	u32 phandle;
};
static struct device_node nodes[10];
static int nnodes;
static struct device_node *node_for(int id)
{
	if (id < 0)
		return NULL;
	for (int i = 0; i < nnodes; ++i)
		if (nodes[i].id == id)
			return &nodes[i];
	assert(nnodes < 10);
	nodes[nnodes] = (struct device_node){id, fdt_get_phandle(dt, id)};
	return &nodes[nnodes++];
}
#define of_find_node_by_path(p) node_for(fdt_path_offset(dt, (p)))
#define of_machine_is_compatible(s) (!fdt_node_check_compatible(dt, 0, (s)))
#define of_device_is_compatible(n,s) (!fdt_node_check_compatible(dt, (n)->id, (s)))
#define of_node_put(n) ((void)(n))
#define of_property_present(n,k) (!!fdt_getprop(dt,(n)->id,k,NULL))
#define of_property_count_strings(n,k) fdt_stringlist_count(dt,(n)->id,k)
#define of_property_read_string_index(n,k,i,p) (!(*(p) = fdt_stringlist_get(dt,(n)->id,k,i,NULL)))
#define of_property_read_string(n,k,p) of_property_read_string_index(n,k,0,p)
static bool of_device_is_available(struct device_node *n)
{
	const char *s = fdt_getprop(dt, n->id, "status", NULL);
	return !s || !strcmp(s, "ok") || !strcmp(s, "okay");
}
static int of_property_count_u32_elems(struct device_node *n, const char *k)
{
	int len;
	return fdt_getprop(dt, n->id, k, &len) && !(len % 4) ? len / 4 : -EINVAL;
}
static int of_property_read_u32_array(struct device_node *n, const char *k, u32 *dst, int len)
{
	const fdt32_t *p = fdt_getprop(dt, n->id, k, NULL);
	if (!p || of_property_count_u32_elems(n, k) < len)
		return -EINVAL;
	for (int i = 0; i < len; ++i)
		dst[i] = fdt32_to_cpu(p[i]);
	return 0;
}
static struct device_node *of_parse_phandle(struct device_node *n, const char *k, int idx)
{
	u32 ref;
	assert(!idx);
	if (of_property_read_u32_array(n, k, &ref, 1))
		return NULL;
	return node_for(fdt_node_offset_by_phandle(dt, ref));
}
static bool no_tag;
static const void *of_get_property(struct device_node *n, const char *k, int *len)
{
	assert(n == of_find_node_by_path("/chosen") && !strcmp(k, "atag,devinfo"));
	return no_tag ? NULL : fdt_getprop(live, fdt_path_offset(live, "/chosen"), k, len);
}
static u32 get_unaligned_le32(const u8 *p)
{
	return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

struct dev_pm_opp_data {
	unsigned long freq, u_volt;
	unsigned int level;
};
struct dev_pm_opp { struct dev_pm_opp_data opp; };
struct device {
	struct dev_pm_opp opp[4];
	int count, qos[2];
};
struct platform_device { struct device dev; };
struct dev_pm_qos_request {
	struct device *dev;
	int type;
};
enum { DEV_PM_QOS_MIN_FREQUENCY, DEV_PM_QOS_MAX_FREQUENCY };
static int registered, opps, refs, pending, fail, calls, unstable;
static bool fault(void)
{
	return fail == ++calls;
}
static struct platform_device *platform_device_register_simple(const char *name, int id,
							       void *res, int nr)
{
	assert(!strncmp(name, "j10-mmopp-", 10) && id == -1 && !res && !nr);
	if (fault())
		return (void *)(intptr_t)-ENOMEM;
	struct platform_device *p = calloc(1, sizeof(*p));
	assert(p);
	p->dev.qos[1] = INT_MAX;
	++registered;
	return p;
}
static void platform_device_unregister(struct platform_device *p)
{
	assert(!p->dev.count && !pending && !refs);
	free(p);
	--registered;
}
static int dev_pm_opp_add_dynamic(struct device *d, struct dev_pm_opp_data *opp)
{
	if (fault())
		return -ENOMEM;
	assert(d->count < 4);
	d->opp[d->count++].opp = *opp;
	++opps;
	return 0;
}
static void dev_pm_opp_remove_all_dynamic(struct device *d)
{
	opps -= d->count;
	d->count = 0;
}
static struct dev_pm_opp *dev_pm_opp_find_freq_exact(struct device *d, unsigned long hz, bool ok)
{
	assert(ok);
	if (fault())
		return (void *)(intptr_t)-EIO;
	for (int i = 0; i < d->count; ++i) {
		if (d->opp[i].opp.freq == hz) {
			++refs;
			return &d->opp[i];
		}
	}
	return (void *)(intptr_t)-ERANGE;
}
#define dev_pm_opp_get_level(p) ((p)->opp.level)
#define dev_pm_opp_get_voltage(p) ((p)->opp.u_volt)
#define dev_pm_opp_get_opp_count(d) (fault() ? -EIO : (d)->count)
#define dev_pm_opp_put(p) do { assert((p) && refs); --refs; } while (0)
static int dev_pm_qos_add_request(struct device *d, struct dev_pm_qos_request *q, int type, int v)
{
	if (fault())
		return -ENOMEM;
	q->dev = d;
	q->type = type;
	d->qos[type] = v;
	++pending;
	return 1;
}
static void dev_pm_qos_remove_request(struct dev_pm_qos_request *q)
{
	assert(q->dev);
	q->dev->qos[q->type] = q->type ? INT_MAX : 0;
	q->dev = NULL;
	--pending;
}
static int dev_pm_qos_read_value(struct device *d, int type)
{
	return d->qos[type] + (unstable && !--unstable ? -1 : 0);
}
