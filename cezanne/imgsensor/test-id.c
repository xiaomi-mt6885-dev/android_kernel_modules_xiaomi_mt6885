// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "imx682-id.h"
#include "../camera/fan53870-voltage.h"

struct j10_cam {
	unsigned int cfg, initial, pcw, id;
	int step, fail, stuck, rst, pdn, mclk, locked, reads, writes, error_reg, xfer;
	int initial_pin, changed;
	int rails, uv[MAIN_RAILS];
	unsigned int timings[10], time_count;
};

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
	int err = fault(c);

	assert(c->locked && !c->rst && !c->mclk);
	if (err)
		return err;
	c->writes++;
	switch (reg) {
	case TG_UPDATE:
		assert(bits == MAIN_TG_UPDATE);
		break;
	case TG_CLR:
		assert(bits == MAIN_TG_PD || bits == MAIN_TG_SEL);
		if (!c->stuck)
			c->cfg &= ~bits;
		break;
	case TG_SET:
		assert(bits == MAIN_TG_PD || !(bits & ~MAIN_TG_SEL));
		c->cfg |= bits;
		break;
	default:
		assert(0);
	}
	return 0;
}

static int check_source(struct j10_cam *c)
{
	return fault(c) ?: j10_check_pll(0x800001, c->pcw, 1);
}

static int set_reset(struct j10_cam *c, int high)
{
	if (high)
		assert(c->pdn && c->mclk && c->locked);
	c->rst = high;
	return fault(c); /* inject an error after the GPIO transition */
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
	if (enabled && !c->rails) {
		assert(!c->locked && !c->rst && !c->pdn && c->initial_pin);
		assert(c->cfg == c->initial);
	} else if (enabled)
		assert(c->pdn && !c->rst && c->locked &&
		       (c->cfg & (MAIN_TG_PD | MAIN_TG_SEL)) == MAIN_TG_24);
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

static void unlock_bus(struct j10_cam *c)
{
	assert(c->locked && !c->rst && !c->mclk && !c->pdn);
	c->locked = 0;
}

static int read_reg_byte(struct j10_cam *c, unsigned int reg, unsigned char *val)
{
	int ret = fault(c);

	assert(c->locked && c->rst && c->mclk && c->pdn && c->rails == 7);
	assert(reg == (unsigned int)(0x16 + c->reads++));
	if (ret)
		return ret;
	if (c->changed)
		c->cfg |= MAIN_TG_PD;
	*val = reg == 0x16 ? c->id >> 8 : c->id & 0xff;
	return reg == (unsigned int)c->error_reg ? c->xfer : 2;
}

static void wait_ms(struct j10_cam *c, unsigned int delay)
{
	assert(c->time_count < 10);
	c->timings[c->time_count++] = delay;
}

static struct j10_cam initial(unsigned int mux)
{
	/* Other mux/gate fields in the same clock word must remain intact. */
	unsigned int cfg = 0xdad89888 | MAIN_TG_PD | (mux << 16);

	return (struct j10_cam){ .cfg = cfg, .initial = cfg, .id = 0x682, .pcw = 96 << 14 };
}

static struct j10_cam inherited(void)
{
	struct j10_cam c = initial(1);

	c.cfg = c.initial = 0x01010103;
	c.initial_pin = c.mclk = 1;
	return c;
}

static void idle(struct j10_cam *c)
{
	assert(!c->locked && !c->rst && !c->pdn && c->mclk == c->initial_pin && !c->rails);
	assert(c->cfg == c->initial);
}

int main(void)
{
	const unsigned int timing[] = { 1, 1, 2, 3, 5, 5, 3, 2, 1, 1 };
	const int transfers[] = { -ENXIO, -ETIMEDOUT, 0, 1, 3 };
	struct j10_cam c;
	struct j10_result r;
	int errors = 0;
	unsigned int mux;

	assert(IMX682_ADDR == 0x1a);
	assert(j10_uv[0] == fan_voltage(4, fan_selector(4, 1800000, 1804000)));
	assert(j10_uv[1] == 1800000);
	assert(j10_uv[2] == fan_voltage(2, fan_selector(2, 2900000, 2900000)));
	assert(j10_check_pll(0x800001, 96 << 14, 1) == 0);
	assert(j10_check_pll(0x800000, 96 << 14, 1) == -EHOSTDOWN);
	assert(j10_check_pll(0x800001, 96 << 14, 3) == -EHOSTDOWN);
	assert(j10_check_pll(0x800001, 0x1180000, 1) == -ERANGE);
	for (mux = 0; mux < 8; mux++) {
		c = initial(mux);
		assert(j10_identify(&c, &r) == 0 && r.id == 0x0682 && r.read_complete);
		assert(c.reads == 2 && c.time_count == 10);
		assert(memcmp(c.timings, timing, sizeof(timing)) == 0);
		idle(&c);
		int steps = c.step;

		for (int fail = 1; fail <= steps; fail++) {
			c = initial(mux);
			c.fail = fail;
			assert(j10_identify(&c, &r) == -EAGAIN);
			idle(&c);
			errors++;
		}
	}
	for (int reg = 0x16; reg <= 0x17; reg++) {
		for (unsigned int i = 0; i < sizeof(transfers) / sizeof(*transfers); i++) {
			for (int live = 0; live <= 1; ++live) {
				c = live ? inherited() : initial(3);
				c.error_reg = reg;
				c.xfer = transfers[i];
				assert(j10_identify(&c, &r) == (c.xfer < 0 ? c.xfer : -EIO));
				assert(!r.read_complete && !r.id && c.reads == reg - 0x15);
				assert(!r.cleanup_error && !r.unsafe && (!live || !c.writes));
				idle(&c);
			}
		}
	}
	/* Observed 079 LK handoff. Test all fault positions including
	 * restoration and assert there were no clock writes, even on error.
	 */
	int inherited_steps = 0;

	for (int fail = 0; fail <= inherited_steps; fail++) {
		c = inherited();
		c.fail = fail;
		assert(j10_identify(&c, &r) == (fail ? -EAGAIN : 0));
		if (!fail)
			inherited_steps = c.step;
		else
			++errors;
		assert(!c.writes);
		idle(&c);
	}
	c = initial(1);
	c.cfg = c.initial = 0x01010103;
	assert(j10_identify(&c, &r) == -EBUSY && !c.writes && !c.reads);
	idle(&c);
	c = inherited();
	c.changed = 1;
	assert(j10_identify(&c, &r) == -EIO && !c.writes && !c.mclk && !c.rails);
	assert(r.unsafe && r.cleanup_error == -EIO && !c.locked && !c.rst && !c.pdn);
	c = inherited();
	c.id = 0x6820;
	assert(j10_identify(&c, &r) == -ENODEV && r.read_complete && r.id == 0x6820);
	assert(!r.unsafe && !r.cleanup_error && !c.writes);
	idle(&c);
	c = inherited();
	c.pcw++;
	assert(j10_identify(&c, &r) == -ERANGE && !c.writes && !c.reads && !c.time_count);
	idle(&c);
	c = initial(4);
	c.initial_pin = c.mclk = 1;
	c.id = 0x681;
	assert(j10_identify(&c, &r) == -ENODEV && r.read_complete && r.id == 0x681);
	idle(&c);
	c = initial(2);
	c.cfg = c.initial &= ~MAIN_TG_PD;
	assert(j10_identify(&c, &r) == -EBUSY && !c.writes && !c.reads && !c.time_count);
	idle(&c);
	c = initial(0);
	c.pcw++;
	assert(j10_identify(&c, &r) == -ERANGE && !c.writes && !c.reads && !c.time_count);
	idle(&c);
	c = initial(1);
	c.stuck = 1;
	assert(j10_identify(&c, &r) == -EIO && !c.reads);
	idle(&c);
	printf("IMX682 sequence, %d injected failures, mux/PLL, transfer and ID tests passed\n",
	       errors);
	return 0;
}
