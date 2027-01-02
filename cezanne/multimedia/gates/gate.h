/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_GATE_H
#define J10_GATE_H
struct gate_spec {
	const char *name;
	unsigned short set, clear, status;
	unsigned char shift, active_high, hold;
};
struct bank {
	const char *compatible;
	unsigned int base, size, domain, parent;
	struct gate_spec gate[18];
};
#include "banks.h"

struct aperture;
struct gate_state {
	struct aperture *regs;
	const struct bank *bank;
	const struct gate_spec *spec;
	bool changed;
};
static unsigned int spm_read(struct aperture *a, unsigned int offset);
static unsigned int cg_read(struct aperture *a, unsigned int offset);
static void cg_write(struct aperture *a, unsigned int offset, unsigned int bits);

static bool power_on(struct aperture *a, unsigned int id)
{
	return (spm_read(a, 0x16c) & spm_read(a, 0x170) & (1U << id)) &&
	       (spm_read(a, 0x300 + id * 4) & 0x111fU) == 0x0dU;
}

static bool bank_on(struct gate_state *g)
{
	unsigned int domain = g->bank->domain;

	/* The camera RAW islands require CAM, and CAM requires MDP and DIS.
	 * The runtime PM consumer owns domain references until clock release.
	 */
	if (domain >= 23 && (!power_on(g->regs, 19) || !power_on(g->regs, 20)))
		return false;
	if (domain > 23 && !power_on(g->regs, 23))
		return false;
	return power_on(g->regs, domain);
}

static bool gate_is_on(struct gate_state *g)
{
	const struct gate_spec *p = g->spec;

	return !!(cg_read(g->regs, p->status) & (1U << p->shift)) == p->active_high;
}

static int gate_switch(struct gate_state *g, bool on)
{
	const struct gate_spec *p = g->spec;
	unsigned int off = on == p->active_high ? p->set : p->clear;
	unsigned int i;

	cg_write(g->regs, off, 1U << p->shift);
	for (i = 0; i < 32; i++)
		if (gate_is_on(g) == on)
			return 0;
	return -EIO;
}

static int gate_start(struct gate_state *g)
{
	int ret;

	if (!bank_on(g))
		return -EHOSTDOWN;
	g->changed = false;
	if (gate_is_on(g))
		return 0;
	ret = gate_switch(g, true);
	if (!ret)
		g->changed = true;
	else if (!g->spec->hold && bank_on(g))
		gate_switch(g, false);
	return ret;
}

static int gate_stop(struct gate_state *g)
{
	int ret;

	if (!g->changed || g->spec->hold)
		return 0;
	if (!bank_on(g))
		return -EHOSTDOWN;
	ret = gate_switch(g, false);
	if (!ret)
		g->changed = false;
	return ret;
}
#endif
