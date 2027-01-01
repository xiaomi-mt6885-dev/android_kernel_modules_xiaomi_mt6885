// SPDX-License-Identifier: GPL-2.0-only
/* Host-only register model. Link the very same state machine as the module. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define BIT(x) (1u << (x))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#include "j10-sen-power.h"

struct sen {
	unsigned int r[NBLOCKS][1024], writes, bus, polls, fail;
	bool active;
	unsigned int blocked;
};
#define R(s, b, reg) ((s)->r[b][(reg)/4])

static void setup(struct sen *s)
{
	memset(s, 0, sizeof(*s));
	R(s, SPM, CAM_PWR) = CAM_OFF;
	R(s, SPM, 0x16c) = R(s, SPM, 0x170) = 0x10780ffd;
	R(s, SPM, 0x34c) = R(s, SPM, 0x350) = CAM_ON;
	R(s, TOP, 0x20) = 0x01010808;
	R(s, TOP, 0x30) = 0x08030101;
	R(s, TOP, 0xb0) = 0x05050201;
	R(s, TOP, 0xc0) = 0x02010505;
	R(s, PLL, 0x308) = 0x800001;
	R(s, PLL, 0x30c) = 96u << 14;
	R(s, PLL, 0x314) = R(s, PLL, 0x340) = R(s, PLL, 0x34c) = 1;
	R(s, PLL, 0x380) = R(s, PLL, 0x38c) = 1;
	R(s, INFRA, 0x724) = 7;
	R(s, INFRA, 0x258) = 0x51840000;
	R(s, INFRA, 0x2ec) = 0x55554815;
	R(s, CG, 0) = 0xffff;
}

static unsigned int rd(struct sen *s, enum block b, unsigned int reg)
{
	assert(reg < 4096 && !(reg & 3));
	if (b == SEN || b == CG) {
		assert(sen_domain(s, true) && sen_parents(s) && unprotected(s));
		assert(!(R(s, INFRA, 0x724) & BIT(0)));
		assert(!(R(s, INFRA, 0x2ec) & 0x3f));
		assert(!(R(s, INFRA, 0x258) & BIT(22)));
		if (b == SEN)
			assert(!(R(s, CG, 0) & (CAM_LARBS | CAM_SEN)));
		s->bus++;
	}
	return R(s, b, reg);
}

static void wr(struct sen *s, enum block b, unsigned int reg, unsigned int val)
{
	unsigned int old = rd(s, b, reg), i;

	s->writes++;
	if (b == CG) {
		if (reg == 8) {
			assert(val == CAM_LARBS || val == CAM_SEN);
			R(s, CG, 0) &= ~val;
		} else {
			assert(reg == 4 && val == CAM_SEN);
			R(s, CG, 0) |= val;
		}
		return;
	}
	if (b == INFRA) {
		for (i = 0; i < ARRAY_SIZE(cam_prot); i++) {
			const struct protect *p = &cam_prot[i];

			if (p->mask != val)
				continue;
			if (p->set == reg) {
				assert(sen_parents(s));
				assert(rd(s, SPM, 0x16c) & PG_CAM);
				if (i) {
					const struct protect *prev = &cam_prot[i - 1];

					assert((rd(s, INFRA, prev->ack) & prev->mask) == prev->mask);
				}
				R(s, INFRA, p->en) |= val;
				R(s, INFRA, p->ack) |= val;
				return;
			}
			if (p->set + 4 == reg) {
				R(s, INFRA, p->en) &= ~val;
				R(s, INFRA, p->ack) &= ~val;
				R(s, INFRA, 0x724) |= BIT(1);
				if (sen_domain(s, false) || (s->blocked & 1))
					R(s, INFRA, 0x724) |= BIT(0);
				if (sen_domain(s, false) || (s->blocked & 2))
					R(s, INFRA, 0x2ec) |= 0x15;
				if (sen_domain(s, true) && (s->blocked & 4))
					R(s, INFRA, 0x258) |= BIT(22);
				return;
			}
		}
		assert(0);
	}
	assert(b == SPM);
	if (reg == 0) {
		assert(val == 0x0b160001);
		R(s, SPM, 0) = val;
		return;
	}
	assert(reg == CAM_PWR && !((old ^ val) & ~0x11fu));
	if ((val & 0xc) == 0xc) {
		R(s, SPM, 0x16c) |= PG_CAM;
		R(s, SPM, 0x170) |= PG_CAM;
	} else if (!(val & 0xc)) {
		assert((val & CAM_MASK) == CAM_OFF);
		R(s, SPM, 0x16c) &= ~PG_CAM;
		R(s, SPM, 0x170) &= ~PG_CAM;
		s->active = false;
	}
	if (val & BIT(8)) {
		if (s->active) {
			for (i = 0; i < ARRAY_SIZE(cam_prot); i++) {
				const struct protect *p = &cam_prot[i];
				assert((rd(s, INFRA, p->ack) & p->mask) == p->mask);
				assert((rd(s, INFRA, p->en) & p->mask) == p->mask);
			}
		}
		val |= BIT(12);
	} else {
		val &= ~BIT(12);
		if (!s->active && !(s->blocked & 1))
			R(s, INFRA, 0x724) &= ~BIT(0);
		if (!s->active && !(s->blocked & 2))
			R(s, INFRA, 0x2ec) &= ~0x15;
		s->active = true;
	}
	R(s, SPM, reg) = val;
}

static int wait_mask(struct sen *s, enum block b, unsigned int reg,
		     unsigned int mask, unsigned int expect)
{
	unsigned int val = rd(s, b, reg);

	if (++s->polls == s->fail)
		return -ETIMEDOUT;
	assert((val & mask) == expect || s->blocked);
	return (val & mask) == expect ? 0 : -ETIMEDOUT;
}

static int cycle(struct sen *s, bool bus)
{
	int ret = sen_up(s), off;

	if (ret)
		return ret;
	ret = ready(s);
	if (!ret && bus) {
		ret = sen_gates(s);
		if (!ret) {
			rd(s, SEN, 0x410);
			ret = sen_disable(s);
		}
	}
	off = sen_down(s);
	return off ?: ret;
}

int main(void)
{
	struct sen s;
	unsigned int i, b, reg, bit, calls, checked = 0, faults = 0;

	setup(&s);
	assert(!preflight(&s) && !s.writes);
	assert(!cycle(&s, false) && !s.bus && !preflight(&s));
	assert(!cycle(&s, true) && s.bus && !preflight(&s));
	for (i = 0; i < 2; i++) {
		setup(&s);
		assert(!cycle(&s, i));
		calls = s.polls;
		for (unsigned int j = 1; j <= calls; j++) {
			setup(&s);
			s.fail = j;
			assert(cycle(&s, i));
			assert(i || !s.bus);
			if (!sen_domain(&s, false))
				assert((rd(&s, SPM, 0x16c) & PG_CAM) &&
				       (rd(&s, SPM, 0x170) & PG_CAM));
			faults++;
		}
	}
	for (i = 1; i < 8; i++) {
		setup(&s);
		s.blocked = i;
		assert(cycle(&s, true) == -ETIMEDOUT && !s.bus && !preflight(&s));
	}
	setup(&s);
	for (b = SPM; b <= PLL; b++) {
		for (reg = 0; reg < 4096; reg += 4) {
			for (bit = 0; bit < 32; bit++) {
				R(&s, b, reg) ^= BIT(bit);
				if (preflight(&s)) {
					unsigned int writes = s.writes;
					assert(sen_up(&s) && s.writes == writes && !s.bus);
					checked++;
				}
				R(&s, b, reg) ^= BIT(bit);
			}
		}
	}
	assert(checked >= 140 && faults >= 40);
	printf("SENINF simulation passed: %u rejected preconditions, %u polling faults\n",
	       checked, faults);
	return 0;
}
