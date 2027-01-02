// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
static inline u32 get_unaligned_le32(const u8 *p)
{
	return p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
#include "j10-lvts.h"
#include "stock-lvts.h"

struct fake {
	u32 regs[7][64];
	int checks, reads, fail_at;
};

static int clock_check(void *data)
{
	struct fake *fake = data;

	return ++fake->checks == fake->fail_at ? -EIO : 0;
}

static u32 read_word(void *data, unsigned int tc, unsigned int offset)
{
	struct fake *fake = data;

	assert(tc < 7 && !(offset & 3) && offset < 256);
	++fake->reads;
	return fake->regs[tc][offset / 4];
}

static void setup(struct fake *f)
{
	unsigned int tc, point, idx = 0;
	memset(f, 0, sizeof(*f));
	for (tc = 0; tc < ARRAY_SIZE(stock_count); tc++) {
		u32 *reg = f->regs[tc];
		assert(stock_offset[tc] == j10_lvts_offset(tc));
		assert(stock_count[tc] == j10_lvts_count[tc]);
		reg[0xe4 / 4] = 1;
		reg[0x4c / 4] = 0x81 + tc;
		reg[0x40 / 4] = 0x13121110;
		reg[0x48 / 4] = 0x300;
		reg[0] = 0x200 | ((1U << stock_count[tc]) - 1);
		for (point = 0; point < stock_count[tc]; ++point) {
			reg[0x54 / 4 + point] = 6200 + idx;
			reg[0x90 / 4 + point] = 0x10000 + 16384 - 10 * idx++;
		}
	}
	assert(idx == 17);
}

int main(int argc, char **argv)
{
	struct fake f;
	struct j10_lvts_io io = { &f, clock_check, read_word };
	u8 tag[4 * 221] = { 220 };
	int golden, temp, expected, ret;
	unsigned int raw, tc, point, i, mask;
	unsigned int tests = 0;
	assert(argc == 2);
	golden = atoi(argv[1]);
	assert(golden > 0 && golden < 255);
	assert(j10_lvts_golden(NULL, sizeof(tag)) == -EINVAL);
	assert(j10_lvts_golden(tag, sizeof(tag)) == -ENODATA);
	tag[(LVTS_ADDRESS_INDEX_1 + 1) * 4 + 3] = 0xff;
	assert(j10_lvts_golden(tag, sizeof(tag)) == -ENODATA);
	tag[(LVTS_ADDRESS_INDEX_1 + 1) * 4 + 3] = golden;
	for (i = 0; i < sizeof(tag); ++i)
		assert(j10_lvts_golden(tag, i) == -EINVAL);
	assert(j10_lvts_golden(tag, sizeof(tag)) == golden);
	assert(j10_lvts_temp(0x14000, -1, &temp) == -EINVAL);

	for (g_golden_temp = 1; g_golden_temp < 255; ++g_golden_temp) {
		for (raw = 0; raw < 65536; ++raw) {
			temp = -999999;
			assert(j10_lvts_temp(raw, g_golden_temp, &temp) == -ENODATA);
			ret = j10_lvts_temp(raw | 0x10000, g_golden_temp, &temp);
			expected = lvts_raw_to_temp(raw, 0);
			if (raw == 0 || raw == 0xffff)
				assert(ret == -ENODATA);
			else if (expected < -40000 || expected > 150000)
				assert(ret == -ERANGE);
			else
				assert(!ret && temp == expected);
			if (ret)
				assert(temp == -999999);
			++tests;
		}
	}
	printf("PASS %u raw and calibration pairs vs stock plus invalid MSR tests\n", tests);

	g_golden_temp = golden;
	setup(&f);
	assert(j10_lvts_hottest(&io, 0, golden, &temp) == -EINVAL);
	assert(j10_lvts_hottest(&io, 0x80, golden, &temp) == -EINVAL);
	for (mask = 1; mask < 128; ++mask) {
		unsigned int idx = 0;
		expected = -40001;
		for (tc = 0; tc < 7; ++tc) {
			for (point = 0; point < stock_count[tc]; ++point) {
				if (mask & (1U << tc))
					expected = lvts_raw_to_temp(16384 - 10 * idx, 0);
				++idx;
			}
		}
		assert(!j10_lvts_hottest(&io, mask, golden, &temp));
		assert(temp == expected);
	}
	setup(&f);
	f.fail_at = 1;
	assert(j10_lvts_hottest(&io, 127, golden, &temp) == -EIO);
	assert(!f.reads);
	for (i = 2; i <= 14; ++i) {
		setup(&f);
		f.fail_at = i;
		temp = 0;
		assert(j10_lvts_hottest(&io, 127, golden, &temp) == -EIO);
		assert(!temp);
	}
	for (tc = 0; tc < 7; ++tc) {
		static const unsigned int checks[] = { 0, 0x3c, 0x40, 0x48, 0x4c, 0xe4 };
		for (i = 0; i < ARRAY_SIZE(checks); ++i) {
			setup(&f);
			f.regs[tc][checks[i] / 4] ^= (checks[i] == 0x3c ? 2 : 1);
			assert(j10_lvts_hottest(&io, 127, golden, &temp) < 0);
		}
		for (point = 0; point < stock_count[tc]; ++point) {
			setup(&f);
			f.regs[tc][0x54 / 4 + point] = 0;
			assert(j10_lvts_hottest(&io, 127, golden, &temp) == -ENODATA);
			setup(&f);
			f.regs[tc][0x90 / 4 + point] = 0x4000;
			assert(j10_lvts_hottest(&io, 127, golden, &temp) == -ENODATA);
		}
	}
	puts("PASS all 127 groups, 17 sensors, paused/unconfigured, missing calibration, clock loss");
}
