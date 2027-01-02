// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
#include "sample.h"
#include "mtk_dvfsrc_reg_v2.h"
#define VCORE_DVFS_OPP_NUM 22
static u32 stock_level;
static u32 dvfsrc_read(unsigned int offset)
{
	assert(offset == DVFSRC_CURRENT_LEVEL);
	return stock_level;
}
static unsigned int vcore[22], ddr[22], labels[1024];
#include "reference.h"
_Static_assert(J10_COUNT == 22 && J10_BASIC == DVFSRC_BASIC_CONTROL &&
	       J10_LAST == DVFSRC_LAST && J10_REC0 == DVFSRC_RECORD_0_0 &&
	       RECORD_SHIFT == 0x20 && J10_LEVEL == DVFSRC_CURRENT_LEVEL &&
	       J10_TARGET == DVFSRC_TARGET_LEVEL && DVFSRC_EN_SHIFT == 0 &&
	       DVFSRC_OUT_EN_SHIFT == 8 && FORCE_EN_CUR_SHIFT == 14 &&
	       FORCE_EN_TAR_SHIFT == 15, "MT6885 IP layout");

struct mock {
	u32 a, b, slot, ctrl, target, error_bit;
	unsigned int reads, guards, fail_guard, fail_read;
};

static int check_status(void *ctx)
{
	struct mock *m = ctx;

	return ++m->guards == m->fail_guard ? -EIO : 0;
}

static u32 read_mock(void *ctx, unsigned int reg)
{
	struct mock *m = ctx;
	u32 v;

	assert(reg < 0x1000 && !(reg & 3));
	m->reads++;
	if (reg == DVFSRC_BASIC_CONTROL)
		v = m->ctrl;
	else if (reg == DVFSRC_LAST)
		v = m->slot;
	else if (reg == DVFSRC_TARGET_LEVEL)
		v = m->target;
	else if (reg == DVFSRC_CURRENT_LEVEL)
		v = m->guards == 1 ? m->a : m->b;
	else if (reg >= DVFSRC_RECORD_0_0 && reg < DVFSRC_RECORD_0_0 + 8 * RECORD_SHIFT &&
		 !((reg - DVFSRC_RECORD_0_0) % RECORD_SHIFT))
		v = 0x12345678 ^ reg;
	else {
		v = labels[reg / 4];
		assert(v);
	}
	return m->reads == m->fail_read ? v ^ m->error_bit : v;
}

static int sample(struct mock *m)
{
	struct j10_state result = { 42, 42, 42, 42 }, orig = result;
	struct j10_source io = { m, check_status, read_mock };
	int ret;

	m->reads = m->guards = 0;
	ret = j10_sample(&io, &result);
	if (ret)
		assert(!memcmp(&orig, &result, sizeof(result)));
	else {
		stock_level = m->a;
		assert(result.mask == stock_level && result.opp == (u32)get_cur_vcore_dvfs_opp());
		assert(result.vcore == vcore[result.opp] && result.ddr == ddr[result.opp]);
		assert(m->reads == 20 && m->guards == 3);
	}
	return ret;
}

int main(void)
{
	unsigned int good = 0, mutations = 0, switches = 0;
	struct j10_state out;
	struct mock m = { .ctrl = 0x66b8014b };

	reference();
	for (unsigned int x = 0; x < (1U << 22); x++) {
		stock_level = x;
		if (__builtin_popcount(x) == 1) {
			assert(!j10_decode(x, &out));
			assert(out.opp == (u32)get_cur_vcore_dvfs_opp());
			assert(out.vcore == vcore[out.opp] && out.ddr == ddr[out.opp]);
			good++;
		} else {
			assert(j10_decode(x, &out) == -ENODATA);
		}
	}
	assert(good == 22);
	for (unsigned int i = 22; i < 32; i++)
		assert(j10_decode(1U << i, &out) == -ENODATA);
	assert(j10_decode(UINT32_MAX, &out) == -ENODATA);
	for (unsigned int i = 0; i < 22; i++) {
		m.a = m.b = 1U << i;
		for (unsigned int slot = 0; slot < 8; slot++) {
			m.slot = slot;
			assert(!sample(&m));
			for (m.fail_read = 1; m.fail_read <= 20; m.fail_read++) {
				for (unsigned int bit = 0; bit < 32; bit++) {
					m.error_bit = 1U << bit;
					assert(sample(&m) < 0);
					mutations++;
				}
			}
			m.fail_read = 0;
			for (m.fail_guard = 1; m.fail_guard <= 3; m.fail_guard++) {
				assert(sample(&m) == -EIO);
				assert(m.reads == (m.fail_guard - 1) * 10);
			}
			m.fail_guard = 0;
		}
		for (unsigned int b = 0; b < 22; b++) {
			if (b == i)
				continue;
			m.b = 1U << b;
			assert(sample(&m) == -EAGAIN);
			switches++;
		}
	}
	m.b = m.a;
	m.slot = 8;
	assert(sample(&m) == -ENODATA && m.reads == 3);
	m.slot = 0;
	for (unsigned int bit = 0; bit < 32; bit++) {
		m.target = 1U << bit;
		assert(sample(&m) == -EAGAIN && m.reads == 2);
	}
	m.target = 0;
	for (m.ctrl = 0; m.ctrl <= 0xffff; m.ctrl++)
		assert(!sample(&m) == ((m.ctrl & 0xc101) == 0x101));
	assert(!j10_guard_values(1, 0, 0) && j10_guard_values(0, 0, 0));
	assert(j10_guard_values(2, 0, 0) && j10_guard_values(-1UL, 0, 0));
	assert(j10_guard_values(1, 1U << 15, 0) && j10_guard_values(1, 0, 1U << 7));
	printf("PASS 4194304 masks, %u stock corners x8 records, %u single-bit changes, "
	       "%u torn transitions, 65536 controls, 32 busy targets and guard failures\n",
	       good, mutations, switches);
}
