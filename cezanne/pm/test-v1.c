// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint32_t u32;
typedef uint64_t u64;

#include "j10-mcupm.h"
#include "j10-v1.h"
#include "mtk_lp_plat_apmcu_mbox.h"

struct request {
	unsigned int clocks, reads;
	unsigned int fail;
	u32 result;
};

static int clock_gate(void *priv)
{
	struct request *r = priv;

	assert(r->clocks < 2 && r->clocks == r->reads);
	return ++r->clocks == r->fail ? -EAGAIN : 0;
}

static u32 read_task(void *priv, unsigned int box, unsigned int byte)
{
	struct request *r = priv;

	assert(r->clocks == 1 && !r->reads);
	assert(box == APMCU_MCUPM_MBOX_ID);
	assert(byte == APMCU_MCUPM_MBOX_TASK_STA * sizeof(u32));
	r->reads++;
	return r->result;
}

static void task(u32 raw, unsigned int fail)
{
	struct request r = { .result = raw, .fail = fail };
	const struct j10_v1_ops ops = {
		.priv = &r, .clock = clock_gate, .read = read_task,
	};
	struct j10_mcupm_sample s = { .task = 3, .task_ready = true };
	int ret = j10_v1_task(&ops, &s);

	assert(r.reads == (fail != 1));
	assert(r.clocks == (fail == 1 ? 1 : 2));
	if (fail || raw > MCUPM_TASK_PAUSE) {
		assert(ret == (fail ? -EAGAIN : -EPROTO));
		assert(!s.task_ready && s.task == ~0U);
	} else {
		assert(ret == 0 && s.task == raw);
		assert(s.task_ready == (raw == MCUPM_TASK_INIT_FINISH || raw == MCUPM_TASK_WAIT));
	}
}

static u64 cell(const char *arg)
{
	char *end;
	unsigned long val = strtoul(arg, &end, 16);

	assert(end != arg && !*end && val <= UINT32_MAX);
	return val;
}

int main(int argc, char **argv)
{
	unsigned int b, i, top, infra, mux;

	assert(argc == 1 + (1 + J10_NR_BOXES * J10_NR_RES) * 4);
	assert(!cell(argv[1]) && cell(argv[2]) == 0x10301000);
	assert(!cell(argv[3]) && cell(argv[4]) == 0xb800);
	argv += 5;
	for (b = 0; b < J10_NR_BOXES; ++b) {
		for (i = 0; i < J10_NR_RES; ++i, argv += 4) {
			u64 start = (cell(argv[0]) << 32) | cell(argv[1]);
			u64 size = (cell(argv[2]) << 32) | cell(argv[3]);

			assert(!j10_v1_check(b, i, start, size));
			assert(j10_v1_check(b, i, start + 4, size) == -EINVAL);
			assert(j10_v1_check(b, i, start, size - 1) == -EINVAL);
			assert(j10_v1_check(b, i, start, size + (1ULL << 32)) == -EINVAL);
			assert(j10_v1_check(b, i, start + (1ULL << 32), size) == -EINVAL);
			assert(j10_v1_check(b, (i + 1) % J10_NR_RES, start, size) == -EINVAL);
		}
	}
	assert(j10_v1_check(J10_NR_BOXES, 0, 0, 0) == -EINVAL);
	assert(j10_v1_check(0, J10_NR_RES, 0, 0) == -EINVAL);
	for (top = 0; top < 2; ++top)
		for (infra = 0; infra < 2; ++infra)
			for (mux = 0; mux < 4; ++mux) {
				int err = top || infra ? -EAGAIN : mux == 3 ? -ENODATA : 0;
				u32 cfg = (top << 31) | (mux << 24);
				u32 sta = infra << 7;

				assert(j10_v1_running(cfg, sta) == err);
				assert(j10_v1_running(cfg | 0x7cffffff, sta | 0xffffff7f) == err);
			}
	for (i = 0; i <= 2; ++i) {
		for (b = MCUPM_TASK_UNINIT; b <= MCUPM_TASK_PAUSE + 1; ++b)
			task(b, i);
		task(~0U, i);
	}
	puts("PASS v1 mailbox ranges, alias and bounds checks, clock gating, task states and interrupted reads");
	return 0;
}
