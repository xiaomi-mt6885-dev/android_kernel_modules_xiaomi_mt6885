// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the staged module's actual polling, debounce and input code. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stddef.h>
#include <errno.h>
#include <limits.h>
#include "accdet-state.h"

struct mutex { bool held; };
struct work_struct { int unused; };
struct delayed_work { struct work_struct work; unsigned int delay; bool pending; };
struct regmap { unsigned int reg[0x2700]; int fail; };
struct input_dev { bool hp, mic; int key, down, up, sync; };
struct iio_channel { int mv, reads; bool detach, replug, released; };
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define to_delayed_work(w) container_of(w,struct delayed_work,work)
#define mutex_lock(l) do { assert(!(l)->held); (l)->held = true; } while (0)
#define mutex_unlock(l) do { assert((l)->held); (l)->held = false; } while (0)
#define delayed_work_pending(w) ((w)->pending)
#define cancel_delayed_work(w) ((w)->pending = false)
#define mod_delayed_work(q,w,t) do { (w)->pending = true; (w)->delay = (t); } while (0)
#define msecs_to_jiffies(t) (t)
static int regmap_read(struct regmap *m, int addr, unsigned int *val)
{
	if (m->fail == addr)
		return -EIO;
	*val = m->reg[addr];
	return 0;
}
static void input_report_key(struct input_dev *i, int key, bool on)
{
	if (on) {
		assert(i->mic && !i->key);
		i->down++;
		i->key = key;
	} else {
		assert(i->key == key);
		i->up++;
		i->key = 0;
	}
}
static void input_report_switch(struct input_dev *i, int sw, bool on)
{
	assert(!i->key);
	if (sw == SW_HEADPHONE_INSERT)
		i->hp = on;
	else {
		assert(sw == SW_MICROPHONE_INSERT);
		i->mic = on;
	}
}
static void input_sync(struct input_dev *i)
{
	assert(!i->hp || !i->mic);
	i->sync++;
}
static int iio_read_channel_processed(struct iio_channel *adc, int *mv);
#include "host-driver.h"

static struct regmap pmic, sw;
static struct input_dev input;
static struct iio_channel channel;
static struct j10_fsa f;
static void route(bool on)
{
	mutex_lock(&f.lock);
	report_output(&f, on);
	mutex_unlock(&f.lock);
}
static int iio_read_channel_processed(struct iio_channel *adc, int *mv)
{
	assert(!f.lock.held);
	adc->reads++;
	if (adc->detach) {
		route(false);
		if (adc->replug)
			route(true);
	}
	if (adc->released)
		pmic.reg[J10_CON25] = 1 << 6;
	*mv = adc->mv;
	return *mv < 0 ? -EIO : 0;
}
static void reset(void)
{
	pmic = (struct regmap){};
	sw = (struct regmap){};
	input = (struct input_dev){};
	channel = (struct iio_channel){};
	f = (struct j10_fsa){ .map = &sw, .pmic = &pmic, .input = &input,
			      .adc = &channel, .limits = {0,80,220,400} };
	pmic.reg[J10_BIAS1] = 0x55;
	pmic.reg[J10_CON1] = 1;
	sw.reg[FSA_STATUS] = 0xfa;
}
static void sample(int ab)
{
	assert(f.poll.pending);
	f.poll.pending = false;
	pmic.reg[J10_CON25] = ab << 6;
	j10_poll(&f.poll.work);
	assert(!f.lock.held);
}
static void headset(void)
{
	reset();
	route(true);
	sample(1);
	assert(f.poll.delay >= 10 && !input.sync);
	sample(1);
	assert(input.mic && !input.hp && input.sync == 1);
}
static void adc_mv(int mv)
{
	channel.mv = mv;
	pmic.reg[J10_ADC5] = 0x8000 | ((mv * 4096 + 1799) / 1800);
}
static void press(int mv, int expected)
{
	adc_mv(mv);
	sample(0);
	assert(!input.key);
	if (expected)
		assert(f.poll.delay >= 10);
	sample(0);
	assert(input.key == expected);
	int reads = channel.reads;
	sample(0);
	assert(input.key == expected && channel.reads == reads);
}
int main(void)
{
	reset();
	assert(j10_thresholds(f.limits));
	assert(!j10_thresholds((unsigned int[]){0,80,80,400}));
	assert(!j10_thresholds((unsigned int[]){1,80,220,400}));
	assert(!j10_thresholds((unsigned int[]){0,80,220,1800}));
	assert(j10_offset(0x80) == 64 && j10_offset(0x81) == -64);
	assert(j10_offset(0xff) == -1 && j10_offset(0x01) == 0);
	assert(!j10_button(INT_MAX, 64, f.limits) && !j10_button(INT_MIN, -64, f.limits));
	for (int row = 0; row < 256; row++) {
		int offset = row > 128 ? -((257 - row) / 2) : row / 2;
		assert(offset == j10_offset(0xaa00 | row));
		for (int raw = 0; raw < 4096; raw++) {
			int mv = raw * 1800 / 4096;
			int v = mv - offset;
			int key = v < 80 ? KEY_MEDIA : v < 220 ? 257 : v < 400 ? 258 : 0;
			assert(j10_valid_adc(mv, raw | 0x8000) && !j10_valid_adc(mv, raw));
			assert(j10_button(mv, offset, f.limits) == key);
		}
	}
	puts("PASS 256 efuse offsets x 4096 ADC codes, end-exclusive key thresholds");
	route(true);
	sample(0);
	assert(input.hp && !input.mic && !input.key && !channel.reads);
	sample(1);
	sample(0);
	assert(input.hp && !input.mic && input.sync == 1 && !channel.reads);
	sample(1);
	sample(1);
	assert(input.mic && !input.hp && input.sync == 2);
	for (int mv = 0; mv <= 400; mv++) {
		press(mv, mv < 80 ? KEY_MEDIA : mv < 220 ? 257 : mv < 400 ? 258 : 0);
		sample(1);
		assert(input.mic && !input.key && input.up == input.down);
	}
	assert(input.down == 400);
	press(123, 257);
	route(false);
	assert(!input.mic && !input.hp && !input.key && !f.poll.pending && input.down == input.up);
	puts("PASS slow insertion, bouncing mic, 401 button levels, hold and unplug");
	for (int fail = 0; fail < 10; fail++) {
		headset();
		adc_mv(80);
		switch (fail) {
		case 0: pmic.reg[J10_ADC5] &= ~0x8000; break;
		case 1: channel.mv = 0; break;
		case 2: channel.mv = -1; break;
		case 3: channel.released = true; break;
		case 4: pmic.fail = J10_ADC5; break;
		case 5: f.adc = NULL; break;
		case 6: pmic.fail = J10_CON25; break;
		case 7: pmic.fail = J10_CON1; break;
		case 8: pmic.fail = J10_BIAS1; break;
		case 9: sw.fail = FSA_STATUS; break;
		}
		sample(0);
		sample(0);
		assert(!input.down && !input.key);
	}
	headset();
	adc_mv(79); sample(0);
	adc_mv(80); sample(0); sample(0);
	assert(!input.down);
	for (int ab = 2; ab <= 3; ab++) {
		headset();
		press(50, KEY_MEDIA);
		sample(ab);
		assert(!input.key && !input.hp && input.down == input.up);
		assert(input.mic == (ab == 2));
	}
	puts("PASS invalid AB, unplug AB, uncalibrated keys, ADC/I2C errors and press bounce");
	for (int replug = 0; replug < 2; replug++) {
		headset();
		adc_mv(85);
		sample(0);
		channel.detach = true;
		channel.replug = replug;
		sample(0);
		assert(!input.down && !input.mic && !input.hp && f.poll.pending == replug);
		if (replug) {
			sample(0);
			assert(input.hp && !input.key);
		}
	}
	for (int fail = 0; fail < 5; fail++) {
		headset();
		press(55, KEY_MEDIA);
		switch (fail) {
		case 0: pmic.reg[J10_CON1] = 0; break;
		case 1: pmic.reg[J10_BIAS1] = 0x54; break;
		case 2: pmic.reg[J10_BIAS1] = 0x45; break;
		case 3: pmic.reg[J10_BIAS1] = 0x1055; break;
		case 4: sw.reg[FSA_STATUS] = 5; break;
		}
		for (int i = 0; i < 25; i++)
			sample(0);
		assert(!f.poll.pending && !input.key && !input.mic && input.hp == (fail != 4));
		assert(input.down == input.up);
	}
	reset();
	f.pmic = NULL;
	route(true);
	assert(input.hp && !input.mic && !f.poll.pending);
	route(false);
	assert(!input.hp);
	puts("PASS mid-conversion detach/replug, power gates, route loss and bounded fallback");
	return 0;
}
