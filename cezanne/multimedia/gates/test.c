// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "gate.h"

struct aperture {
	const struct gate_spec *spec;
	unsigned int spm[256], status, writes, reads;
	bool fault;
};

static unsigned int spm_read(struct aperture *a, unsigned int offset)
{
	assert(offset / 4 < 256 && offset % 4 == 0);
	return a->spm[offset / 4];
}

static unsigned int cg_read(struct aperture *a, unsigned int offset)
{
	assert(offset == a->spec->status);
	a->reads++;
	return a->status;
}

static void cg_write(struct aperture *a, unsigned int offset, unsigned int bits)
{
	assert(bits == (1U << a->spec->shift));
	assert(offset == a->spec->set || offset == a->spec->clear);
	a->writes++;
	if (!a->fault) {
		if (offset == a->spec->set)
			a->status |= bits;
		else
			a->status &= ~bits;
	}
}

static void check(const struct bank *b, const struct gate_spec *p)
{
	struct aperture a = { .spec = p };
	struct gate_state g = { &a, b, p, false };
	const unsigned int bit = 1U << p->shift;
	const unsigned int before = p->active_high ? ~bit : bit;
	unsigned int d = b->domain;
	unsigned int ctrl = 0x300 / 4 + d;

	a.status = before;
	a.spm[0x16c / 4] = ~0U;
	a.spm[0x170 / 4] = ~0U;
	for (unsigned i = 12; i <= 26; i++)
		a.spm[0x300 / 4 + i] = 0xd;
	for (unsigned i = 0; i < 13; i++) {
		if ((0x111f & (1U << i)) == 0)
			continue;
		a.spm[ctrl] ^= 1U << i;
		assert(gate_start(&g) == -EHOSTDOWN && !a.reads && !a.writes);
		a.spm[ctrl] ^= 1U << i;
	}
	for (unsigned i = 0x16c / 4; i <= 0x170 / 4; i++) {
		a.spm[i] ^= 1U << d;
		assert(gate_start(&g) == -EHOSTDOWN && !a.reads && !a.writes);
		a.spm[i] ^= 1U << d;
	}
	if (d >= 23) {
		a.spm[0x16c / 4] ^= 1U << 19;
		assert(gate_start(&g) == -EHOSTDOWN && !a.reads && !a.writes);
		a.spm[0x16c / 4] ^= 1U << 19;
	}
	if (d > 23) {
		a.spm[0x16c / 4] ^= 1U << 23;
		assert(gate_start(&g) == -EHOSTDOWN && !a.reads && !a.writes);
		a.spm[0x16c / 4] ^= 1U << 23;
	}

	a.status = ~before;
	assert(!gate_start(&g) && !gate_stop(&g) && !a.writes);
	a.status = before;
	a.fault = true;
	assert(gate_start(&g) == -EIO && !g.changed);
	a.fault = false;
	a.writes = 0;
	assert(!gate_start(&g) && a.writes == 1 && a.status == (before ^ bit));
	if (!p->hold) {
		a.spm[ctrl] = 0;
		a.reads = 0;
		assert(gate_stop(&g) == -EHOSTDOWN && !a.reads && a.writes == 1);
		a.spm[ctrl] = 0xd;
	}
	assert(!gate_stop(&g));
	assert(a.status == (p->hold ? before ^ bit : before));
	assert(a.writes == (p->hold ? 1U : 2U));
}

int main(void)
{
	unsigned int n = 0;
	for (unsigned i = 0; i < sizeof(banks) / sizeof(*banks); i++) {
		const struct bank *b = banks + i;
		for (unsigned id = 1; id < 18; id++) {
			if (b->gate[id].name) {
				check(b, b->gate + id);
				n++;
			}
		}
	}
	assert(n == 70 && !banks[0].gate[2].name);
	puts("70 gates pass power, borrowed ownership, polarity, readback and unwind tests");
}
