// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t u64;

#include "snapshot.h"
#include <mtk_lp_plat_apmcu_mbox.h>

static u32 mcdi[J10_V1_SLOTS], timer[J10_V1_SLOTS];
static unsigned int fail, flip, clocks, reads, writes;
static struct { u32 base_ver; } timesync_cxt;
#define sys_timer_print(...) ((void)0)
#define mb() ((void)0)
#define SSPM_V2 1
#define CONFIG_MTK_TINYSYS_MCUPM_SUPPORT 1

static void ref_read(int id, void *buf, unsigned int n)
{
	assert(n == 1 && id >= 0 && (unsigned int)id < J10_V1_SLOTS);
	memcpy(buf, &mcdi[id], sizeof(u32));
}
static const struct {
	void (*read)(int, void *, unsigned int);
} mbox[NF_MBOX] = { [MBOX_MCUPM] = { ref_read } };

static int mcupm_mbox_write(unsigned int box, unsigned int offset, void *buf,
			    unsigned int n);
#include "stock.inc"
_Static_assert(MBOX_TABLE_SIZE == J10_V1_SLOTS && MCUPM_MBOX_TOTAL == J10_NR_BOXES,
	       "window dimensions");
_Static_assert(MCUPM_MBOX_OFFSET_TIMESTAMP == 12 &&
	       MCUPM_MBOX_OFFSET_TIMESTAMP + 4 <= MBOX_TABLE_SIZE,
	       "timestamp offsets");
_Static_assert(MCUPM_CM_CTRL == 8 && MCUPM_PWR_CTRL_MASK == 15, "control mask");

static int mcupm_mbox_write(unsigned int box, unsigned int offset, void *buf,
			    unsigned int n)
{
	static const u32 order[] = { MBOX_TICK_H, MBOX_TICK_L, MBOX_TS_L, MBOX_TS_H };

	assert(n == 1 && writes < 4 && box == MCUPM_MBOX_NO_SUSPEND);
	assert(offset == MCUPM_MBOX_OFFSET_TIMESTAMP + order[writes++]);
	memcpy(&timer[offset], buf, sizeof(u32));
	return 0;
}

static int check_clock(void *ctx)
{
	assert(++clocks <= 3);
	return clocks == fail ? -EIO : 0;
}

static u32 read_word(void *ctx, unsigned int box, unsigned int byte)
{
	static const u32 allowed[] = {
		APMCU_MCUPM_MBOX_PWR_CTRL_EN, APMCU_MCUPM_MBOX_L3_CACHE_MODE,
		APMCU_MCUPM_MBOX_BUCK_MODE, APMCU_MCUPM_MBOX_ARMPLL_MODE,
		APMCU_MCUPM_MBOX_TASK_STA, APMCU_MCUPM_MBOX_WAKEUP_CPU,
	};
	u32 val, slot = byte / 4;

	assert(!(byte % 4));
	if (box == APMCU_MCUPM_MBOX_ID) {
		assert(slot == allowed[reads % 6] && clocks == 1 + reads / 6);
		val = mcdi[slot];
	} else {
		assert(box == MCUPM_MBOX_NO_SUSPEND && clocks == 1 + reads / 4);
		assert(slot == MCUPM_MBOX_OFFSET_TIMESTAMP + reads % 4);
		val = timer[slot];
	}
	return val ^ (++reads == flip);
}

static struct j10_mcdi m;
static struct j10_timesync t;

static int run(bool time)
{
	const struct j10_v1_ops io = { NULL, check_clock, read_word };
	unsigned char original[sizeof(m) + sizeof(t)];
	int ret;

	memcpy(original, &m, sizeof(m));
	memcpy(original + sizeof(m), &t, sizeof(t));
	reads = clocks = 0;
	ret = time ? j10_read_timesync(&io, &t) : j10_read_mcdi(&io, &m);
	if (ret) {
		assert(!memcmp(original, &m, sizeof(m)));
		assert(!memcmp(original + sizeof(m), &t, sizeof(t)));
	}
	assert(clocks == (fail ? fail : 3));
	assert(reads == (clocks - 1) * (time ? 4U : 6U));
	return ret;
}

int main(void)
{
	const u32 invalid[][2] = {
		{APMCU_MCUPM_MBOX_PWR_CTRL_EN, MCUPM_PWR_CTRL_MASK + 1},
		{APMCU_MCUPM_MBOX_L3_CACHE_MODE, NF_MCUPM_L3_MODE},
		{APMCU_MCUPM_MBOX_BUCK_MODE, NF_MCUPM_BUCK_MODE},
		{APMCU_MCUPM_MBOX_ARMPLL_MODE, NF_MCUPM_ARMPLL_MODE},
		{APMCU_MCUPM_MBOX_TASK_STA, MCUPM_TASK_PAUSE + 1},
		{APMCU_MCUPM_MBOX_WAKEUP_CPU, 8},
	};
	unsigned int cases = 0;

	assert(run(false) == -ENODATA && run(true) == -ENODATA);
	mcdi[APMCU_MCUPM_MBOX_AP_READY] = ~0U;
	for (u32 mask = 0; mask <= MCUPM_PWR_CTRL_MASK; mask++)
	for (u32 l = 0; l < NF_MCUPM_L3_MODE; l++)
	for (u32 b = 0; b < NF_MCUPM_BUCK_MODE; b++)
	for (u32 p = 0; p < NF_MCUPM_ARMPLL_MODE; p++)
	for (u32 s = 0; s <= MCUPM_TASK_PAUSE; s++)
	for (u32 c = 0; c < 8; c++) {
		mcdi[APMCU_MCUPM_MBOX_PWR_CTRL_EN] = mask;
		mcdi[APMCU_MCUPM_MBOX_L3_CACHE_MODE] = l;
		mcdi[APMCU_MCUPM_MBOX_BUCK_MODE] = b;
		mcdi[APMCU_MCUPM_MBOX_ARMPLL_MODE] = p;
		mcdi[APMCU_MCUPM_MBOX_TASK_STA] = s;
		mcdi[APMCU_MCUPM_MBOX_WAKEUP_CPU] = c;
		if (!cases++) {
			assert(run(false) == -ENODATA);
			continue;
		}
		assert(!run(false) && m.ctrl == mask && m.l3 == l && m.state.task == s);
		assert(!!(m.ctrl & 8) == mtk_mcupm_cm_is_notified());
		assert((int)m.buck == mtk_get_mcupm_buck_mode());
		assert((int)m.pll == mtk_get_mcupm_pll_mode());
		assert((int)m.wake_cpu == mtk_get_preferred_cpu_wakeup());
		assert(m.state.task_ready == mtk_mcupm_is_ready());
	}
	for (unsigned int i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
		u32 id = invalid[i][0], old = mcdi[id];
		mcdi[id] = invalid[i][1];
		assert(run(false) == -EPROTO);
		mcdi[id] = ~0U;
		assert(run(false) == -EPROTO);
		mcdi[id] = old;
	}
	printf("PASS %u MCDI combinations including empty, 5 stock getters and 12 invalid values\n", cases);
	for (u32 i = 0; i < 65536; i++) {
		u64 tick = (u64)(i * 40571U & 0x0fffffff) << 32 | (i * 65537U);
		u64 ts = tick ^ 0x0fffffffffffffffULL;

		timesync_cxt.base_ver = i & 7;
		writes = 0;
		sys_timer_timesync_update_sspm(i & 8, tick, ts);
		assert(writes == 4 && !run(true) && t.tick == tick && t.ts == ts);
		assert(t.frozen == !!(i & 8) && t.version == (i & 7));
	}
	for (u32 i = 1; i < 16; ++i) {
		timer[MCUPM_MBOX_OFFSET_TIMESTAMP + MBOX_TS_H] ^= i << 28;
		assert(run(true) == -EAGAIN);
		timer[MCUPM_MBOX_OFFSET_TIMESTAMP + MBOX_TS_H] ^= i << 28;
	}
	puts("PASS 65536 stock MCUPM timer writes and 15 mismatched headers");
	for (flip = 1; flip <= 12; flip++) {
		assert(run(false) == -EAGAIN);
		if (flip <= 8)
			assert(run(true) == -EAGAIN);
	}
	flip = 0;
	for (fail = 1; fail <= 3; fail++)
		assert(run(false) == -EIO && run(true) == -EIO);
	puts("PASS 20 torn reads and 6 clock errors without publishing partial results");
	return 0;
}
