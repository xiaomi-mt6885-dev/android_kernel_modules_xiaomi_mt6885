// SPDX-License-Identifier: GPL-2.0-only
/* Build the real driver with a device tree, devres, IRQ and SPMI test double. */
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define __init
#define __exit
#define MODULE_LICENSE(...)
#define MODULE_DESCRIPTION(...)
#define MODULE_PARM_DESC(...)
#define module_param_cb(name, ops, arg, mode) _Static_assert(mode == 0400, "status mode")
#define module_param(name, type, mode) _Static_assert(mode == 0400, "listen mode")
#define module_init(...)
#define module_exit(...)
#define IRQ_TYPE_LEVEL_HIGH 4
#define IRQ_TYPE_EDGE_RISING 1
#define IRQF_ONESHOT 1
#define IRQF_NO_AUTOEN 2
#define DL_FLAG_AUTOREMOVE_CONSUMER 4
#define IRQ_HANDLED 1
#define GFP_KERNEL 0
#define DEVICE_ATTR_RO(name) struct device_attribute dev_attr_##name
#define ATTRIBUTE_GROUPS(name) struct attribute **name##_groups[] = { name##_attrs }
typedef int irqreturn_t;
struct attribute { int unused; };
struct device_attribute { struct attribute attr; };
struct kernel_param;
struct kernel_param_ops {
	int (*get)(char *, const struct kernel_param *);
	int (*set)(const char *, const struct kernel_param *);
};
struct device_node { int refs; bool disabled; };
struct device {
	struct device_node *of_node;
	const char *driver;
	int refs, lock;
	void *data;
};
struct spmi_device { struct device dev; int usid; };
struct platform_device { struct device dev; };
struct of_phandle_args { struct device_node *np; int args_count; unsigned args[2]; };
struct of_device_id { const char *compatible; };
struct platform_driver {
	struct {
		const char *name;
		const struct of_device_id *of_match_table;
		struct attribute ***dev_groups;
	} driver;
};
struct irq_domain { struct device_node *node; };
struct irq_data { struct irq_domain *domain; int num, type; };
struct regmap { struct device *owner; unsigned val[0x18f]; };
struct mutex { int held; };
static void mutex_init(struct mutex *m) { m->held = 0; }
static void mutex_lock(struct mutex *m) { assert(!m->held++); }
static void mutex_unlock(struct mutex *m) { assert(!--m->held); }

static struct device_node root, reg[2], chip[2];
static struct platform_device therm, supplier[2];
static struct spmi_device spmi[2];
static struct irq_domain domains[2];
static struct irq_data lines[4];
static struct regmap maps[2];
static int board, dt_fail, missing, busy, count, fail_read, links, fail_req;
static int calls, armed, fails, mode, expected;
static void (*cleanup)(void *);
static irqreturn_t (*handler)(int, void *);
static struct device_node *ref(struct device_node *np) { np->refs++; return np; }
static void of_node_put(struct device_node *np) { if (np) assert(--np->refs >= 0); }
static bool of_machine_is_compatible(const char *name)
{
	return board & (!strcmp(name, "xiaomi,cezanne") ? 1 : 2);
}
static struct device_node *of_find_node_by_path(const char *path)
{
	if (!strcmp(path, "/mt6315_them_intr"))
		return ref(&root);
	if (!strcmp(path, "/spmi@10027000/mt6315@6/mt6315_6_regulator"))
		return ref(&reg[0]);
	assert(!strcmp(path, "/spmi@10027000/mt6315@7/mt6315_7_regulator"));
	return ref(&reg[1]);
}
static bool of_device_is_available(struct device_node *np) { return !np->disabled; }
static bool of_device_is_compatible(struct device_node *np, const char *s)
{
	return !strcmp(s, np == &root ? "mediatek,mt6315_therm_intr" : "mediatek,mt6315");
}
static struct device_node *of_get_parent(struct device_node *np) { return ref(&chip[np - reg]); }
static int of_irq_count(struct device_node *np) { return dt_fail == 1 ? 4 : 6; }
static int of_property_count_strings(struct device_node *np, const char *prop)
{
	return dt_fail == 2 ? 5 : 6;
}
static int of_property_match_string(struct device_node *np, const char *prop, const char *s)
{
	const char *names[] = {"6315_6_temp_l","6315_6_temp_h","6315_6_rcs0",
			       "6315_7_temp_l","6315_7_temp_h","6315_7_rcs0"};
	for (int i = 0; i < 6; i++)
		if (!strcmp(s, names[i]))
			return dt_fail == 3 ? !i : i;
	return -EINVAL;
}
static int of_irq_parse_one(struct device_node *np, int i, struct of_phandle_args *a)
{
	if (dt_fail == 4)
		return -EINVAL;
	a->np = ref(&reg[(i / 3) ^ (dt_fail == 5)]);
	a->args_count = dt_fail == 6 ? 1 : 2;
	a->args[0] = dt_fail == 7 ? 7 : 4 + i % 3;
	a->args[1] = dt_fail == 8 ? 2 : (i % 3 == 2 ? 4 : 1);
	return 0;
}
static struct platform_device *of_find_device_by_node(struct device_node *np)
{
	struct platform_device *p = &supplier[np - reg];
	p->dev.refs++;
	return p;
}
static struct spmi_device *spmi_find_device_by_of_node(struct device_node *np)
{
	struct spmi_device *p = &spmi[np - chip];
	p->dev.refs++;
	return p;
}
static void put_device(struct device *dev) { assert(!--dev->refs && !dev->lock); }
static bool device_trylock(struct device *dev)
{
	if ((busy == 1 && dev == &supplier[1].dev) || (busy == 2 && dev == &spmi[1].dev))
		return false;
	assert(!dev->lock++ && dev->refs);
	return true;
}
static void device_unlock(struct device *dev) { assert(!--dev->lock); }
static const char *dev_driver_string(struct device *dev) { assert(dev->lock); return dev->driver; }
static bool device_is_bound(struct device *dev) { assert(dev->lock); return !!dev->driver; }
static struct regmap *dev_get_regmap(struct device *dev, void *name)
{
	assert(dev->lock && !name);
	return dev == &spmi[0].dev ? &maps[0] : &maps[1];
}
static struct device *regmap_get_device(struct regmap *map) { return map->owner; }
static int regmap_read(struct regmap *map, unsigned addr, unsigned *v)
{
	assert(map->owner->lock);
	assert(addr == 0xb || addr == 0x187 || addr == 0x18a || addr == 0x18d || addr == 0x18e);
	if (++count == fail_read)
		return -EIO;
	*v = map->val[addr];
	return 0;
}
static struct irq_domain *irq_find_host(struct device_node *np)
{
	return (missing & (1 << (np - reg))) ? NULL : &domains[np - reg];
}
static struct device_node *irq_domain_get_of_node(struct irq_domain *d) { return d->node; }
static int device_link_add(struct device *dev, struct device *provider, int flag)
{
	assert(dev == &therm.dev && flag == 4 && provider->lock);
	return ++links;
}
static int platform_get_irq_byname(struct platform_device *p, const char *name)
{
	int i = of_property_match_string(p->dev.of_node, "interrupt-names", name);
	assert(i >= 0 && i % 3 != 2);
	return 100 + i / 3 * 2 + i % 3;
}
static struct irq_data *irq_get_irq_data(int irq) { return &lines[irq - 100]; }
static int irqd_to_hwirq(struct irq_data *d) { return d->num; }
static int irqd_get_trigger_type(struct irq_data *d) { return d->type; }
static void *devm_kzalloc(struct device *dev, size_t n, int flags) { return calloc(1,n); }
static void dev_set_drvdata(struct device *dev, void *data) { dev->data = data; }
static void *dev_get_drvdata(struct device *dev) { return dev->data; }
static int devm_request_threaded_irq(struct device *dev, int irq, void *fn,
				irqreturn_t (*cb)(int, void *), int flags, const char *name, void *data)
{
	assert(irq == calls + 100 && !fn && flags == 3 && !armed && dev->data == data);
	assert(links == 2 && !strstr(name, "rcs"));
	handler = cb;
	return ++calls == fail_req ? -EBUSY : 0;
}
static int devm_add_action_or_reset(struct device *dev, void (*fn)(void *), void *arg)
{
	assert(!armed && dev->data == arg);
	if (fail_req == 5) {
		fn(arg);
		return -ENOMEM;
	}
	cleanup = fn;
	return 0;
}
static void disable_irq_nosync(int irq)
{
	int *bits = mode ? &expected : &armed;
	assert(*bits & (1 << (irq - 100)));
	*bits &= ~(1 << (irq - 100));
}
static void enable_irq(int irq)
{
	int *bits = mode ? &expected : &armed;
	assert(!(*bits & (1 << (irq - 100))));
	assert(mode || (calls == 4 && cleanup));
	*bits |= 1 << (irq - 100);
}
static void release(void)
{
	if (cleanup)
		cleanup(therm.dev.data);
	free(therm.dev.data);
	therm.dev.data = NULL;
	cleanup = NULL;
	links = 0;
	assert(!armed);
}
static int platform_driver_probe(struct platform_driver *drv, int (*fn)(struct platform_device *))
{
	int ret = fn(&therm);
	if (ret)
		release();
	return ret;
}
static void platform_driver_unregister(struct platform_driver *drv) { release(); }
static int __attribute__((format(printf,3,4))) sysfs_emit_at(char *buf, int n, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	int ret = vsnprintf(buf + n, 4096 - n, fmt, ap);
	va_end(ap);
	assert(ret > 0 && n + ret < 4096);
	return ret;
}

#include "driver.inc"

#define pr_info(...)
static int virq_tempL_6 = 100, virq_tempH_6 = 101, virq_tempL_7 = 102, virq_tempH_7 = 103;
#include "stock.inc"
static irqreturn_t (*stock[])(int,void *) = {
	mt6315_6_temp_l_int_handler, mt6315_6_temp_h_int_handler,
	mt6315_7_temp_l_int_handler, mt6315_7_temp_h_int_handler,
};

static void check_refs(void)
{
	assert(!root.refs);
	for (int i = 0; i < 2; i++)
		assert(!reg[i].refs && !chip[i].refs && !supplier[i].dev.refs && !spmi[i].dev.refs);
}

static void reset(void)
{
	check_refs();
	assert(!armed && !links && !cleanup && !therm.dev.data);
	board = 3;
	count = fail_read = busy = calls = fail_req = dt_fail = missing = 0;
	listen = false;
	therm.dev.of_node = &root;
	for (int i = 0; i < 2; i++) {
		spmi[i].usid = 6 + i;
		spmi[i].dev.driver = "mtk-spmi-pmic";
		supplier[i].dev.driver = "mt6315-regulator";
		maps[i] = (struct regmap){ .owner = &spmi[i].dev, .val[11] = 0x15 };
		domains[i].node = &reg[i];
		for (int j = 0; j < 2; j++)
			lines[i * 2 + j] = (struct irq_data){ &domains[i], 4 + j, 1 };
	}
}

int main(void)
{
	char buf[4096];
	unsigned x = 5;
	reset();
	assert(j10_ops.set("1", NULL) == -EPERM);
	for (board = 0; board < 3; board++)
		assert(j10_init() == -ENODEV);
	for (dt_fail = 1; dt_fail <= 8; dt_fail++)
		assert(j10_init() == -EINVAL);
	reset();
	missing = 3;
	assert(!j10_init() && !count && !links && !calls);
	for (int i = 0; i < 256; i++) {
		maps[0].val[0x18e] = i;
		maps[1].val[0x18e] = 255 - i;
		char line[80];
		assert(j10_ops.get(buf, NULL) > 0);
		for (int j = 0; j < 2; j++) {
			int v = j ? 255 - i : i;
			snprintf(line, sizeof(line), "raw=0x%02x back110=%d over125=%d\n",
				 v, !!(v & 16), !!(v & 32));
			assert(strstr(j ? strchr(buf, '\n') + 1 : buf, line));
		}
		assert(!calls && !links && !armed);
	}
	assert(count == 2560 && strstr(buf, "S6 domain=0") && strstr(buf, "S7 domain=0"));
	j10_exit();
	for (int i = 1; i <= 10; i++) {
		reset();
		fail_read = i;
		assert(j10_ops.get(buf, NULL) == -EIO && count == i);
	}
	for (int i = 1; i <= 8; i++) {
		reset();
		switch (i) {
		case 1: supplier[1].dev.driver = NULL; break;
		case 2: spmi[1].dev.driver = "other"; break;
		case 3: maps[1].owner = &spmi[0].dev; break;
		case 4: spmi[1].usid = 3; break;
		case 5: maps[1].val[11] = 0x16; break;
		case 6: busy = 1; break;
		case 7: busy = 2; break;
		case 8: supplier[1].dev.driver = "other"; break;
		}
		assert(j10_ops.get(buf, NULL) < 0 && !calls);
	}
	for (int i = 1; i <= 15; i++) {
		reset();
		listen = true;
		switch (i) {
		case 1: missing = 1; break;
		case 2: missing = 2; break;
		case 3: domains[1].node = &reg[0]; break;
		case 4: lines[3].domain = &domains[0]; break;
		case 5: lines[3].num = 6; break;
		case 6: lines[3].type = 4; break;
		case 7: maps[0].val[0x187] = 0x10; break;
		case 8: maps[1].val[0x18d] = 0x20; break;
		case 9: maps[1].val[0x18a] = 0x20; break;
		case 10: fail_read = 9; break;
		default: fail_req = i - 10; break;
		}
		assert(j10_init() < 0 && !armed && !cleanup && !links);
		assert((i > 10) || !calls);
		fails++;
	}
	reset();
	listen = true;
	assert(!j10_init() && calls == 4 && links == 2 && armed == 10);
	expected = 10;
	for (int i = 0; i < 32768; i++) {
		x = x * 1664525u + 1013904223u;
		int k = x >> 30;
		if (expected & (1 << k)) {
			mode = 1;
			stock[k](100 + k, NULL);
			mode = 0;
		}
		handler(100 + k, therm.dev.data);
		assert(armed == expected);
	}
	assert(events_show(&therm.dev, NULL, buf) > 0);
	printf("%s", buf);
	cleanup(therm.dev.data);
	assert(!armed);
	handler(101, therm.dev.data);
	assert(!armed);
	j10_exit();
	check_refs();
	printf("PASS 256 paired raw values, 8 malformed DT cases, 10 read errors, 8 ownership failures, %d listener failures, 32768 IRQ comparisons against 4.14 and teardown\n", fails);
	return 0;
}
