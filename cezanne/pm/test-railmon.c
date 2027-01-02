// SPDX-License-Identifier: GPL-2.0-only
/* Compare the live reader against the deployed MT6315/MT6359P register map. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))

#include "j10-dvfs.h"
#include "j10-railmon.h"
#include "mt6315-regulator.h"
#include "registers.h"

static const struct j10_sense reference[] = {
	{ "vproc1", MT6315_BUCK_TOP_CON0, 1, MT6315_VBUCK1_DBG4, MT6315_VBUCK1_DBG0, false },
	{ "vsram_proc1", MT6359P_RG_LDO_VSRAM_PROC1_EN_ADDR, 1,
	  MT6359P_DA_VSRAM_PROC1_B_EN_ADDR, MT6359P_DA_VSRAM_PROC1_VOSEL_ADDR, true },
	{ "vproc2", MT6315_BUCK_TOP_CON0, 4, MT6315_VBUCK3_DBG4, MT6315_VBUCK3_DBG0, false },
	{ "vsram_proc2", MT6359P_RG_LDO_VSRAM_PROC2_EN_ADDR, 1,
	  MT6359P_DA_VSRAM_PROC2_B_EN_ADDR, MT6359P_DA_VSRAM_PROC2_VOSEL_ADDR, true },
};

struct mock {
	unsigned int channel, reads, fail, inactive;
	u32 code;
};

static int read_mock(void *priv, u32 addr, u32 *val)
{
	struct mock *m = priv;
	const struct j10_sense *ref = &reference[m->channel];
	u32 regs[] = { ref->enable, ref->status, ref->selector, ref->enable, ref->status };
	u32 bits[] = { ref->mask, 1, m->code, ref->mask, 1 };

	assert(m->reads < ARRAY_SIZE(regs));
	assert(regs[m->reads] == addr);
	*val = bits[m->reads];
	++m->reads;
	if (m->fail == m->reads)
		return -EIO;
	if (m->inactive == m->reads)
		*val = ~*val;
	return 0;
}

static void check(unsigned int channel, u32 code, unsigned int fail, unsigned int inactive)
{
	struct mock m = { .channel = channel, .code = code, .fail = fail, .inactive = inactive };
	struct j10_reader io = { .priv = &m, .read = read_mock };
	struct j10_rail out = { 1, 1, 850000 };
	int ret = j10_rail_sample(&io, channel, &out);
	u32 sel;
	int uv;

	if (channel >= ARRAY_SIZE(reference)) {
		assert(ret == -EINVAL && !m.reads);
	} else if (fail) {
		assert(ret == -EIO && m.reads == fail);
	} else if (inactive) {
		assert(ret == -ENODATA && m.reads == inactive);
	} else {
		assert(m.reads == 5);
		if (reference[channel].sram) {
			sel = channel == 1 ?
				(code >> MT6359P_DA_VSRAM_PROC1_VOSEL_SHIFT) & MT6359P_DA_VSRAM_PROC1_VOSEL_MASK :
				(code >> MT6359P_DA_VSRAM_PROC2_VOSEL_SHIFT) & MT6359P_DA_VSRAM_PROC2_VOSEL_MASK;
			uv = code <= 0xffff && sel < 112 ? 500000 + sel * 6250 : 0;
		} else {
			uv = code < 191 ? code * 6250 : 0;
		}
		if (uv) {
			assert(!ret && out.enabled == 1 && out.on == 1 && out.uv == uv);
			return;
		}
		assert(ret == -ERANGE);
	}
	assert(!out.enabled && !out.on && !out.uv);
}

int main(void)
{
	unsigned int channel, i;

	assert(ARRAY_SIZE(j10_inputs) == ARRAY_SIZE(reference));
	for (channel = 0; channel < ARRAY_SIZE(reference); ++channel) {
		const struct j10_sense *ref = &reference[channel];
		u32 code = ref->sram ? 40 << 8 : 104;

		assert(!strcmp(j10_inputs[channel].name, ref->name));
		assert(j10_inputs[channel].sram == ref->sram);
		for (i = 0; i <= 65535; ++i)
			check(channel, i, 0, 0);
		check(channel, ~0U, 0, 0);
		for (i = 1; i <= 5; ++i) {
			check(channel, code, i, 0);
			if (i != 3)
				check(channel, code, 0, i);
		}
	}
	check(4, 0, 0, 0);
	check(~0U, 0, 0, 0);
	puts("PASS four DA rails vs MT6315/MT6359P headers, 262144 codes, all bus faults and gate changes");
	return 0;
}
