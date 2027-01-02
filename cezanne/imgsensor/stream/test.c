// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
#include "imx682-id.h"

struct j10_cam {
	unsigned char regs[65536];
	unsigned int cfg, id, frame;
	int mclk, pdn, rst, locked, step, fail, writes, lrc, id_seen;
	int rails, uv[MAIN_RAILS], bad_tag, stale, no_stop, corrupt, short_id;
};

#include "preview.h"

static int fault(struct j10_cam *c)
{
	return ++c->step == c->fail ? -EAGAIN : 0;
}

static int tg_read(struct j10_cam *c, unsigned int *cfg)
{
	*cfg = c->cfg;
	return fault(c);
}

static int tg_write(struct j10_cam *c, unsigned int reg, unsigned int bits)
{
	(void)c; (void)reg; (void)bits;
	assert(0 && "do not touch the shared clock");
	return -EINVAL;
}

static int check_source(struct j10_cam *c)
{
	return fault(c) ?: j10_check_pll(0x800001, 96 << 14, 1);
}

static int set_reset(struct j10_cam *c, int high)
{
	if (high)
		assert(c->pdn && c->mclk && c->locked);
	else
		c->regs[0x100] = 0;
	c->rst = high;
	return fault(c);
}

static int set_pdn(struct j10_cam *c, int high)
{
	assert(!c->rst);
	if (high)
		assert(c->locked && c->rails == 7);
	c->pdn = high;
	return fault(c);
}

static int get_mclk_pin(struct j10_cam *c)
{
	return c->mclk;
}

static int set_mclk_pin(struct j10_cam *c, int enabled)
{
	assert(!c->rst);
	if (enabled && !c->rails)
		assert(!c->locked && !c->pdn);
	else if (enabled)
		assert(c->pdn && c->locked && c->cfg == MAIN_TG_24);
	c->mclk = enabled;
	return fault(c);
}

static int set_supply(struct j10_cam *c, enum j10_rail rail, int uv)
{
	assert(!c->pdn && !c->rst && !c->mclk && !c->locked);
	assert(c->rails == (1 << rail) - 1);
	assert(uv == j10_uv[rail]);
	c->uv[rail] = uv;
	return fault(c);
}

static int enable_supply(struct j10_cam *c, enum j10_rail rail)
{
	int ret = fault(c);

	assert(c->uv[rail] == j10_uv[rail]);
	if (!ret)
		c->rails |= 1 << rail;
	return ret;
}

static int verify_supply(struct j10_cam *c, enum j10_rail rail, int uv)
{
	assert(c->rails & (1 << rail));
	assert(c->uv[rail] == uv);
	return fault(c);
}

static int disable_supply(struct j10_cam *c, enum j10_rail rail)
{
	int ret = fault(c);

	assert(!c->locked && !c->rst && !c->pdn && !c->mclk);
	assert(c->rails == (2 << rail) - 1);
	if (!ret)
		c->rails &= ~(1 << rail);
	return ret;
}

static int lock_bus(struct j10_cam *c)
{
	int ret = fault(c);

	assert(!c->locked);
	if (!ret)
		c->locked = 1;
	return ret;
}

static void reacquire(struct j10_cam *c)
{
	assert(!c->locked && c->rst && c->mclk && c->pdn);
	c->locked = 1;
}

static void unlock_bus(struct j10_cam *c)
{
	assert(c->locked);
	assert((c->rst && c->pdn && c->mclk && c->regs[0x100]) ||
	       (!c->rst && !c->mclk && !c->pdn));
	c->locked = 0;
}

static void check_bus(struct j10_cam *c)
{
	assert(c->locked && c->rst && c->mclk && c->pdn && c->rails == 7);
}

static int read_reg_byte(struct j10_cam *c, unsigned int reg, unsigned char *val)
{
	check_bus(c);
	assert(reg == 0x16 || reg == 0x17);
	*val = reg == 0x16 ? c->id >> 8 : c->id & 0xff;
	c->id_seen |= 1 << (reg - 0x16);
	return fault(c) ?: (c->short_id ? 1 : 2);
}

static int eeprom_read(struct j10_cam *c, unsigned int addr, unsigned char *value)
{
	check_bus(c);
	assert(c->id_seen == 3);
	if (addr == 0x0de2 || addr == 0x0de3)
		*value = c->bad_tag == (int)addr ? 0 : addr - 0x0de1;
	else {
		assert(addr >= 0x0de8 && addr < 0x0de8 + 504);
		*value = addr & 255;
	}
	return fault(c);
}

static int sensor_read(struct j10_cam *c, unsigned int addr, unsigned char *value)
{
	check_bus(c);
	assert(c->id_seen == 3 && addr < ARRAY_SIZE(c->regs));
	*value = c->regs[addr];
	if (addr == 5) {
		if (!c->regs[0x100])
			*value = c->no_stop && c->frame ? 0 : 255;
		else
			*value = c->stale ? 7 : c->frame++ % 255;
	}
	if (c->corrupt && addr == 0x034f)
		*value ^= 1;
	return fault(c);
}

static int sensor_write(struct j10_cam *c, unsigned int addr, unsigned char value)
{
	check_bus(c);
	assert(c->id_seen == 3 && c->id == IMX682_ID && addr < ARRAY_SIZE(c->regs));
	if ((addr >= 0x7b00 && addr < 0x7bfc) || (addr >= 0x7c00 && addr < 0x7cfc)) {
		assert(addr == (unsigned int)(c->lrc < 252 ? 0x7b00 : 0x7c00) + c->lrc % 252);
		assert(value == ((0x0de8 + c->lrc) & 255));
		c->lrc++;
	}
	c->writes++;
	c->regs[addr] = value;
	return fault(c);
}

static void wait_ms(struct j10_cam *c, unsigned int delay)
{
	(void)c;
	assert(delay >= 1 && delay <= 5);
}

static void initial(struct stream *s)
{
	memset(s, 0, sizeof(*s));
	s->cam.id = IMX682_ID;
	s->cam.cfg = MAIN_TG_24;
	s->cam.mclk = 1;
	s->cam.regs[0x101] = 0x83;
}

static void idle(struct stream *s)
{
	struct j10_cam *c = &s->cam;

	assert(!c->locked && !c->rst && !c->pdn && c->mclk && !c->rails);
	assert(!s->live && !s->rails && !s->locked && !s->restore_pin);
}

int main(void)
{
	struct stream s;
	int i, n, ret;

	initial(&s);
	assert(!start_sensor(&s));
	assert(start_sensor(&s) == -EBUSY);
	assert(s.live && !s.locked && !s.cam.locked && s.cam.regs[0x100]);
	assert(s.cam.regs[0x101] == 0x80 && s.cam.regs[0x138] == 1);
	assert(s.cam.lrc == 504 && s.cam.frame >= 2);
	assert(s.cam.writes == 639 + 74 + 504 + 3);
	assert(!stop_sensor(&s));
	idle(&s);
	n = s.cam.step;
	for (i = 1; i <= n; i++) {
		initial(&s);
		s.cam.fail = i;
		ret = start_sensor(&s);
		if (!ret)
			ret = stop_sensor(&s);
		assert(ret == -EAGAIN);
		idle(&s);
	}
	initial(&s);
	s.cam.id++;
	assert(start_sensor(&s) == -ENODEV && !s.cam.writes);
	idle(&s);
	initial(&s);
	s.cam.short_id = 1;
	assert(start_sensor(&s) == -EIO && !s.cam.writes);
	idle(&s);
	initial(&s);
	s.cam.stale = 1;
	assert(start_sensor(&s) == -ETIMEDOUT);
	idle(&s);
	initial(&s);
	s.cam.corrupt = 1;
	assert(start_sensor(&s) == -EIO && !s.cam.frame);
	idle(&s);
	initial(&s);
	s.cam.cfg |= MAIN_TG_PD;
	assert(start_sensor(&s) == -EIO && !s.cam.writes);
	idle(&s);
	for (i = 0x0de2; i <= 0x0de3; i++) {
		initial(&s);
		s.cam.bad_tag = i;
		assert(!start_sensor(&s) && !s.cam.lrc);
		assert(!stop_sensor(&s));
		idle(&s);
	}
	initial(&s);
	s.cam.no_stop = 1;
	assert(!start_sensor(&s));
	assert(stop_sensor(&s) == -ETIMEDOUT);
	idle(&s);
	assert(s.poisoned && start_sensor(&s) == -EBUSY);
	printf("IMX682 preview: %d single faults, ID, LRC, readback, frame and standby tests passed\n", n);
	return 0;
}
