// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>

#define BIT(n) (1u << (n))
#define module_param_named(name, var, type, mode) _Static_assert(mode == 0400, "param")
#define MODULE_PARM_DESC(...)
#define IRQF_ONESHOT 1
#define IRQF_NO_AUTOEN 2
#define IRQ_TYPE_LEVEL_HIGH 4
#define IRQ_TYPE_EDGE_RISING 1
#define IRQ_HANDLED 1
#define IRQ_NONE 0
#define MT6315_REG_WIDTH 8
#define MT6315_SWCID_H 0xb
#define GFP_KERNEL 0
#define dev_err(...) ((void)0)
#define dev_info(...)
#define dev_notice(...)
#define irq_domain_xlate_twocell 2
#define handle_level_irq 1
typedef int irqreturn_t;
typedef unsigned long irq_hw_number_t;

struct mutex { int held; };
static void mutex_init(struct mutex *l) { l->held = 0; }
static void mutex_lock(struct mutex *l) { assert(!l->held++); }
static void mutex_unlock(struct mutex *l) { assert(!--l->held); }
struct device_node { int index, refs; };
struct device { struct device_node *of_node; struct device *parent; };
struct platform_device { struct device dev; };
struct spmi_device { struct device dev; unsigned usid; };
struct of_phandle_args { struct device_node *np; unsigned args_count, args[4]; };
struct regmap { struct device *owner; unsigned val[0x18f]; };
struct pmic_irq_data { unsigned sta_reg; };
struct mt6315_chip {
	struct device *dev;
	struct regmap *regmap;
	unsigned slave_id;
	struct irq_domain *irq_domain;
	struct pmic_irq_data *irq_data;
};
struct irq_data { struct irq_domain *domain; unsigned hwirq, type; void *data; };
struct irq_chip {
	const char *name;
	void (*irq_enable)(struct irq_data *);
	void (*irq_disable)(struct irq_data *);
	void (*irq_bus_lock)(struct irq_data *);
	void (*irq_bus_sync_unlock)(struct irq_data *);
	int (*irq_set_type)(struct irq_data *, unsigned);
};
struct irq_domain_ops {
	int (*map)(struct irq_domain *, unsigned, unsigned long);
	int xlate;
};
struct irq_domain {
	struct device_node *node;
	void *host_data;
	const struct irq_domain_ops *ops;
	unsigned v[8];
};

static struct fixture {
	struct device_node pmic, node;
	struct spmi_device spmi;
	struct platform_device pdev;
	struct mt6315_chip chip;
	struct regmap map;
	struct irq_domain domain;
	struct irq_data parent;
	struct irq_data child[2];
	void *mem;
	void (*release)(void *);
	irqreturn_t (*thread)(int, void *);
	int enabled;
} f[2];
static struct device_node pin;
static struct irq_domain eint = { .node = &pin };
static struct pmic_irq_data legacy = { .sta_reg = 0x18d };
static int fault, io, fail_io, writes, delivered, acked, last, stale, board;
static bool reference;
enum failures {
	OTHER_OWNER = 1, BUSY, NO_SP, PIN_BAD, TRIGGER_BAD, DUP,
	PARSE, NO_IRQ, BAD_HW, BAD_TYPE, NO_MEM, REQUEST, DOMAIN, ACTION, NO_DATA,
};
static bool of_machine_is_compatible(const char *s) { return board; }
static bool of_device_is_compatible(struct device_node *np, const char *s)
{
	return !strcmp(s, np == &pin ? "mediatek,mt6885-pinctrl" : "mediatek,mt6315");
}
static const char *dev_driver_string(struct device *d)
{
	return fault == OTHER_OWNER ? "other" : "mtk-spmi-pmic";
}
static struct device *regmap_get_device(struct regmap *m) { return m->owner; }
static bool of_property_read_bool(struct device_node *np, const char *name)
{
	return !strcmp(name, "interrupt-controller");
}
static struct irq_domain *irq_find_host(struct device_node *np)
{
	return fault == BUSY || f[np->index].domain.host_data ? &f[np->index].domain : NULL;
}
static int of_irq_count(struct device_node *np) { return fault == DUP ? 2 : 1; }
static struct spmi_device *spmi_find_device_by_of_node(struct device_node *np)
{
	if (fault == NO_SP)
		return NULL;
	np->refs++;
	return &f[np->index].spmi;
}
static void spmi_device_put(struct spmi_device *s) { assert(!--s->dev.of_node->refs); }
static int of_irq_parse_one(struct device_node *np, int idx, struct of_phandle_args *a)
{
	unsigned id = np->index ? 167 : 1;
	assert(!idx);
	if (fault == PARSE)
		return -EINVAL;
	*a = (struct of_phandle_args){ &pin, 4, {id, fault == TRIGGER_BAD ? 1 : 4,
						fault == PIN_BAD ? 3 : id, 0} };
	pin.refs++;
	return 0;
}
static void of_node_put(struct device_node *n) { assert(!--n->refs); }
static int platform_get_irq(struct platform_device *p, int idx)
{
	return fault == NO_IRQ ? -ENXIO : 10 + p->dev.of_node->index;
}
static struct irq_data *irq_get_irq_data(unsigned irq)
{
	return fault == NO_DATA ? NULL : &f[irq-10].parent;
}
static struct device_node *irq_domain_get_of_node(struct irq_domain *d) { return d->node; }
static unsigned long irqd_to_hwirq(struct irq_data *d) { return d->hwirq; }
static unsigned irqd_get_trigger_type(struct irq_data *d) { return d->type; }
static void *irq_data_get_irq_chip_data(struct irq_data *d) { return d->data; }
static struct irq_data *child(unsigned n)
{
	assert(n >= 100 && n <= 103);
	return &f[(n-100)/2].child[(n-100)%2];
}
static int irq_set_chip_data(unsigned n, void *data)
{
	child(n)->data = data;
	return 0;
}
static struct irq_chip *ic;
static void irq_set_chip_and_handler(unsigned n, struct irq_chip *chip, int handler)
{
	assert(child(n)->data && handler == 1);
	ic = chip;
}
static void irq_set_nested_thread(unsigned n, bool nested) { assert(nested && child(n)->data); }
static void irq_set_noprobe(unsigned n) { assert(child(n)->data); }
static unsigned irq_find_mapping(struct irq_domain *d, unsigned n) { return d->v[n]; }
static void irq_dispose_mapping(unsigned v)
{
	struct irq_data *d = child(v);
	assert(d->domain->v[d->hwirq] == v);
	d->domain->v[d->hwirq] = 0;
	d->data = NULL;
}
static void irq_domain_remove(struct irq_domain *d)
{
	for (int i = 0; i < 8; i++)
		assert(!d->v[i]);
	d->host_data = NULL;
}
static struct device_node *dev_fwnode(struct device *dev) { return dev->of_node; }
static struct irq_domain *irq_domain_create_linear(struct device_node *np, int width,
					  const struct irq_domain_ops *ops, void *data)
{
	struct fixture *s = &f[np->index];
	assert(s->thread && !s->enabled && width == 8 && ops->xlate == 2);
	if (fault == DOMAIN)
		return NULL;
	s->domain = (struct irq_domain){ .node=np, .host_data=data, .ops=ops };
	return &s->domain;
}
static int regmap_read(struct regmap *m, int addr, unsigned *v)
{
	assert(addr == 11 || addr == 0x187 || addr == 0x18a || addr == 0x18d);
	if (++io == fail_io)
		return -EIO;
	*v = m->val[addr];
	return 0;
}
static int regmap_write(struct regmap *m, unsigned addr, unsigned val)
{
	assert(val == 16 || val == 32);
	assert(addr == 0x188 || addr == 0x189 || addr == 0x18d);
	if (++io == fail_io)
		return -EIO;
	if (addr == 0x18d) {
		assert((m->val[addr] & val) && last >= 100);
		acked++;
		m->val[addr] &= ~val;
	} else if (!stale) {
		if (addr == 0x188)
			m->val[0x187] |= val;
		else
			m->val[0x187] &= ~val;
	}
	writes++;
	return 0;
}
static void *devm_kzalloc(struct device *dev, size_t size, int flags)
{
	return fault == NO_MEM ? NULL : (f[dev->of_node->index].mem = calloc(1, size));
}
static int request_threaded_irq(int irq, void *fn, irqreturn_t (*thread)(int, void *),
				unsigned flags, const char *name, void *arg)
{
	struct fixture *s = &f[irq-10];
	assert(!fn && flags == 3 && !s->thread && !s->enabled && arg == s->mem);
	if (fault == REQUEST)
		return -EBUSY;
	s->thread = thread;
	return 0;
}
static void free_irq(int irq, void *data)
{
	struct fixture *s = &f[irq-10];
	assert(s->thread && s->mem == data);
	s->enabled = 0;
	s->thread = NULL;
}
static int devm_add_action_or_reset(struct device *dev, void (*cb)(void *), void *data)
{
	if (fault == ACTION) {
		cb(data);
		return -ENOMEM;
	}
	f[dev->of_node->index].release = cb;
	return 0;
}
static void change(int irq, bool enable)
{
	if (irq < 100) {
		struct fixture *s = &f[irq-10];
		assert(s->thread && s->release && s->enabled != enable);
		s->enabled = enable;
		return;
	}
	struct irq_data *d = child(irq);
	ic->irq_bus_lock(d);
	(enable ? ic->irq_enable : ic->irq_disable)(d);
	ic->irq_bus_sync_unlock(d);
}
static void disable_irq_nosync(int irq) { change(irq, false); }
static void enable_irq(int irq) { change(irq, true); }

#include "consumer.inc"
static struct j10_alarms alarms;
static void handle_nested_irq(unsigned v)
{
	last = v;
	if (!reference) {
		delivered++;
		j10_alarm(v, &alarms);
	}
}
#include "parent.inc"
#include "stock.inc"

static void reset(void)
{
	assert(!pin.refs);
	alarms = (struct j10_alarms){};
	for (int i=0; i<2; i++) {
		struct fixture *s = &f[i];
		assert(!s->thread && !s->enabled && !s->domain.host_data && !s->pmic.refs);
		free(s->mem);
		*s = (struct fixture){};
		s->pmic.index = s->node.index = i;
		s->spmi.usid = i+6;
		s->spmi.dev.of_node = &s->pmic;
		s->pdev.dev = (struct device){ &s->node, &s->spmi.dev };
		s->map.owner = &s->spmi.dev;
		s->map.val[11] = 0x15;
		s->chip = (struct mt6315_chip){ &s->pdev.dev, &s->map, i+6, &s->domain, &legacy };
		s->parent = (struct irq_data){ &eint, i ? 167 : 1, 4, NULL };
	}
	j10_thermal_irq = true;
	board = 1;
	fault = io = fail_io = writes = acked = delivered = last = stale = 0;
}

static void install(void)
{
	for (int i = 0; i < 2; i++) {
		struct fixture *s = &f[i];
		struct irq_domain *d = &s->domain;
		j10_optional_irqs(&s->pdev, &s->chip);
		assert(s->enabled && d->host_data && s->thread && !writes);
		for (int k = 0; k < 8; k++) {
			if (k == 4 || k == 5) {
				unsigned v = 100 + i*2 + k-4;
				struct irq_data *line = &s->child[k-4];
				*line = (struct irq_data){ d, k, 1, NULL };
				assert(!d->ops->map(d, v, k));
				assert(ic->irq_set_type(line, 4) == -EINVAL);
				assert(!ic->irq_set_type(line, 1));
				d->v[k] = v;
				alarms.pair[i].irq[k-4] = v;
			} else
				assert(d->ops->map(d, 0, k) == -EINVAL);
		}
		alarms.pair[i].high_next = true;
	}
	alarms.running = true;
	enable_irq(101);
	enable_irq(103);
	assert(f[0].map.val[0x187] == 32 && f[1].map.val[0x187] == 32);
}
static void detach(void)
{
	j10_stop(&alarms);
	for (int i=0; i<2; i++) {
		struct fixture *s = &f[i];
		s->release(s->mem);
		assert(!(s->map.val[0x187] & 0x30));
	}
}
int main(void)
{
	struct fixture *s = &f[0];
	assert(!j10_thermal_irq);
	reset();
	j10_thermal_irq = false;
	j10_optional_irqs(&s->pdev, &s->chip);
	assert(!io && !s->mem);
	reset();
	s->chip.slave_id = 3;
	j10_optional_irqs(&s->pdev, &s->chip);
	assert(!io && !s->mem);
	reset();
	board = 0;
	j10_optional_irqs(&s->pdev, &s->chip);
	assert(!io && !s->mem);
	for (int i = 1; i <= 25; i++) {
		reset();
		fault = i;
		switch (i) {
		case BAD_TYPE: s->parent.type = 1; break;
		case BAD_HW: s->parent.hwirq = 2; break;
		case 16: s->map.val[11] = 0x22; break;
		case 17: s->map.val[0x187] = 0x80; break;
		case 18: s->map.val[0x18d] = 1; break;
		case 19: s->map.val[0x18a] = 16; break;
		case 20: s->map.owner = NULL; break;
		case 21: s->spmi.usid = 3; break;
		default: if (i >= 22) fail_io = i-21;
		}
		assert(j10_install(&s->pdev, &s->chip) < 0);
		assert(!writes && !s->enabled && !s->domain.host_data && !s->thread);
	}
	reset();
	install();
	unsigned x = 21617;
	for (int i = 0; i < 32768; i++) {
		x = x * 1664525u + 1013904223u;
		int n = x >> 31;
		struct fixture *p = &f[n];
		unsigned bit = p->map.val[0x187];
		assert(p->enabled && (bit == 32 || bit == 16));
		p->map.val[0x18d] = bit;
		reference = true;
		last = 0;
		assert(mt6315_irq_handler(n+10, &p->chip) == IRQ_HANDLED);
		int expected = last;
		assert(expected >= 100 && !p->map.val[0x18d]);
		reference = false;
		last = 0;
		p->map.val[0x18d] = bit;
		assert(p->thread(n+10, p->mem) == IRQ_HANDLED);
		assert(p->enabled && expected == last && !p->map.val[0x18d]);
		assert(p->map.val[0x187] == (bit ^ 0x30));
	}
	assert(acked == 65536 && delivered == 32768);
	detach();
	for (int i = 0; i < 256; i++) {
		reset();
		install();
		s->map.val[0x18d] = i;
		s->thread(10, s->mem);
		if (i == 32)
			assert(s->enabled && delivered == 1 && acked == 1);
		else
			assert(!s->enabled && !delivered && !acked && s->map.val[0x18d] == (unsigned)i);
		assert(f[1].enabled);
		detach();
	}
	for (int i = 1; i <= 11; i++) {
		reset();
		install();
		s->map.val[0x18d] = 32;
		if (i <= 8)
			fail_io = io + i;
		else if (i == 9)
			stale = 1;
		else if (i == 10)
			s->domain.v[5] = 0;
		else
			s->map.val[0x187] |= 64;
		s->thread(10, s->mem);
		assert(!s->enabled && !acked && f[1].enabled);
		stale = 0;
		detach();
		if (i == 11)
			assert(s->map.val[0x187] == 64);
	}
	reset();
	puts("PASS default off, 25 setup failures, 32768 stock parent and actual child comparisons, 256 status bytes, 11 runtime faults and dual-domain cleanup");
	return 0;
}
