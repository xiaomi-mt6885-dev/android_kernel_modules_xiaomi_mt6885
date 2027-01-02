/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_PREVIEW_H
#define J10_PREVIEW_H
struct reg8 { unsigned short reg; unsigned char value; };
#include "tables.h"
struct stream {
	struct j10_cam cam;
	bool live, poisoned, locked;
	int rails, restore_pin;
};
static int sensor_write(struct j10_cam *c, unsigned int addr, unsigned char value);
static int sensor_read(struct j10_cam *c, unsigned int addr, unsigned char *value);
static int eeprom_read(struct j10_cam *c, unsigned int addr, unsigned char *value);
static void reacquire(struct j10_cam *c);

static int apply(struct j10_cam *c, const struct reg8 *regs, unsigned int n)
{
	unsigned int i;
	int ret;

	for (i = 0; i < n; i++) {
		ret = sensor_write(c, regs[i].reg, regs[i].value);
		if (ret)
			return ret;
	}
	return 0;
}

static int apply_lrc(struct j10_cam *c)
{
	unsigned char data[504], tag;
	unsigned int i;
	int ret;

	ret = eeprom_read(c, 0x0de2, &tag);
	if (ret || tag != 1)
		return ret;
	ret = eeprom_read(c, 0x0de3, &tag);
	if (ret || tag != 2)
		return ret;
	/* Do not leave a half-populated correction table after a read failure. */
	for (i = 0; i < sizeof(data); i++) {
		ret = eeprom_read(c, 0x0de8 + i, data + i);
		if (ret)
			return ret;
	}
	for (i = 0; i < sizeof(data); i++) {
		unsigned int reg = (i < 252 ? 0x7b00 : 0x7c00) + i % 252;

		ret = sensor_write(c, reg, data[i]);
		if (ret)
			return ret;
	}
	return 0;
}

static int frame_status(struct j10_cam *c, bool running)
{
	unsigned char prev = 0xff, frame;
	int i, ret;

	for (i = 0; i < (running ? 60 : 20); i++) {
		wait_ms(c, 3);
		ret = sensor_read(c, 5, &frame);
		if (ret)
			return ret;
		if (!running && frame == 0xff)
			return 0;
		if (running && prev != 0xff && frame != 0xff && frame != prev)
			return 0;
		prev = frame;
	}
	return -ETIMEDOUT;
}

static int configure(struct j10_cam *c)
{
	static const struct reg8 verify[] = {
		{ 0x0111, 3 }, { 0x0112, 10 }, { 0x0113, 10 }, { 0x0114, 2 },
		{ 0x034c, 0x12 }, { 0x034d, 0x10 }, { 0x034e, 0x0d }, { 0x034f, 0x90 },
	};
	unsigned char v;
	unsigned int i;
	int ret;

	ret = frame_status(c, false);
	if (!ret)
		ret = apply(c, init_table, ARRAY_SIZE(init_table));
	if (!ret)
		ret = sensor_write(c, 0x0138, 1);
	if (!ret)
		ret = sensor_read(c, 0x0101, &v);
	if (!ret)
		ret = sensor_write(c, 0x0101, v & ~3U);
	if (!ret)
		ret = apply_lrc(c);
	if (!ret)
		ret = apply(c, preview_table, ARRAY_SIZE(preview_table));
	for (i = 0; !ret && i < ARRAY_SIZE(verify); i++) {
		ret = sensor_read(c, verify[i].reg, &v);
		if (!ret && v != verify[i].value)
			ret = -EIO;
	}
	return ret;
}

static int stop_sensor(struct stream *s)
{
	struct j10_cam *c = &s->cam;
	struct j10_result r = {}, *result = &r;
	int ret = 0;

	if (s->live) {
		if (!s->locked) {
			reacquire(c);
			s->locked = true;
		}
		ret = sensor_write(c, 0x0100, 0);
		if (!ret)
			ret = frame_status(c, false);
		s->live = false;
	}
	if (s->locked) {
		J10_OFF(set_reset(c, 0));
		wait_ms(c, 5);
		J10_OFF(set_mclk_pin(c, 0));
		wait_ms(c, 3);
		J10_OFF(set_pdn(c, 0));
		wait_ms(c, 2);
		unlock_bus(c);
		s->locked = false;
	}
	while (s->rails) {
		--s->rails;
		J10_OFF(disable_supply(c, s->rails));
		if (s->rails == MAIN_DVDD)
			wait_ms(c, 1);
	}
	wait_ms(c, 1);
	if (s->restore_pin) {
		J10_OFF(tg_expect(c, MAIN_TG_24));
		J10_OFF(check_source(c));
		if (!r.unsafe)
			J10_OFF(set_mclk_pin(c, 1));
		s->restore_pin = 0;
	}
	if (ret || r.cleanup_error)
		s->poisoned = true;
	return ret ?: r.cleanup_error;
}

/* Borrow LK's running 24 MHz signal. Never program clock muxes or PLLs. */
static int start_sensor(struct stream *s)
{
	struct j10_cam *c = &s->cam;
	unsigned char id[2];
	int i, ret;

	if (s->poisoned || s->live || s->locked || s->rails || get_mclk_pin(c) != 1)
		return -EBUSY;
	ret = check_source(c) ?: tg_expect(c, MAIN_TG_24);
	if (ret)
		return ret;
	s->restore_pin = 1;
	ret = set_mclk_pin(c, 0) ?: set_reset(c, 0) ?: set_pdn(c, 0);
	if (ret)
		goto unwind;
	wait_ms(c, 1);
	for (i = 0; i < MAIN_RAILS; i++) {
		ret = set_supply(c, i, j10_uv[i]) ?: enable_supply(c, i);
		if (ret)
			goto unwind;
		s->rails++;
		ret = verify_supply(c, i, j10_uv[i]);
		if (ret)
			goto unwind;
	}
	wait_ms(c, 1);
	ret = lock_bus(c);
	if (ret)
		goto unwind;
	s->locked = true;
	ret = set_pdn(c, 1);
	if (ret)
		goto unwind;
	wait_ms(c, 2);
	ret = tg_expect(c, MAIN_TG_24) ?: check_source(c) ?: set_mclk_pin(c, 1);
	if (ret)
		goto unwind;
	wait_ms(c, 3);
	ret = set_reset(c, 1);
	if (ret)
		goto unwind;
	wait_ms(c, 5);
	ret = check_source(c) ?: tg_expect(c, MAIN_TG_24);
	if (ret)
		goto unwind;
	for (i = 0; i < 2; i++) {
		ret = read_reg_byte(c, 0x16 + i, id + i);
		if (ret != 2) {
			ret = ret < 0 ? ret : -EIO;
			goto unwind;
		}
	}
	if ((id[0] << 8 | id[1]) != IMX682_ID) {
		ret = -ENODEV;
		goto unwind;
	}
	ret = configure(c) ?: check_source(c) ?: tg_expect(c, MAIN_TG_24);
	if (ret)
		goto unwind;
	s->live = true;
	ret = sensor_write(c, 0x0100, 1) ?: frame_status(c, true);
	if (ret)
		goto unwind;
	unlock_bus(c);
	s->locked = false;
	return 0;
unwind:
	stop_sensor(s);
	return ret;
}
#endif
