/* SPDX-License-Identifier: GPL-2.0-only */
/* Included from test-dvfs.c after the production and stock declarations. */
#include "j10-dvfs-rx.h"

static void j10_set_log(u32 *out, u64 stamp, unsigned int idx,
			unsigned int limit, unsigned int base)
{
	struct cpu_dvfs_log orig = {
		.time_stamp_l_log = stamp,
		.time_stamp_h_log = stamp >> 32,
	};

	_Static_assert(sizeof(orig) == 5 * sizeof(u32), "stock log length");
	for (unsigned int d = 0; d < 3; ++d) {
		orig.cluster_opp_cfg[d].limit = limit;
		orig.cluster_opp_cfg[d].base = base;
		orig.cluster_opp_cfg[d].opp_idx_log = (idx + 3 * d) % 16;
		orig.cluster_opp_cfg[d].turbo_bit = 3;
		orig.cluster_opp_cfg[d].cluster_en = 1;
		orig.cluster_opp_cfg[d].sche_idx_log = 17;
		orig.cluster_opp_cfg[d].wfi_idx_log = 4;
		orig.cluster_opp_cfg[d].padd = 127;
	}
	memcpy(out, &orig, sizeof(orig));
}

static void test_rx(void)
{
	struct j10_dvfs_report out;
	u32 pkt[] = { OFFS_LOG_E - 20, OFFS_LOG_S, ~0U, ~0U };
	u32 data[80 * 5];
	u64 start = 0xffffffffULL;
	unsigned int a, b, d, lo, hi, n, runs = 0;
#define DECODE(nw) j10_dvfs_v1_decode(&tables, pkt, 4, data, (nw), &out)
	for (lo = 0; lo < 16; ++lo) {
		for (hi = 0; hi < 16; ++hi) {
			for (a = 0; a < 16; ++a) {
				j10_set_log(data, start, a, lo, hi);
				if (lo > hi) {
					assert(DECODE(5) == -EPROTO && !out.count);
					continue;
				}
				assert(!DECODE(5) && out.count == 1 && out.first == start);
				for (d = 0; d < 3; ++d) {
					unsigned int idx = (a + 3 * d) % 16;
					assert(out.latest[d].opp == idx);
					assert(out.latest[d].base == hi && out.latest[d].limit == lo);
					if (d == 2)
						continue;
					idx = idx < lo ? lo : idx > hi ? hi : idx;
					assert(out.cpu[d].index == idx && out.cpu[d].khz == stock_khz[d][idx]);
					assert(out.cpu[d].min_khz == stock_khz[d][hi]);
					assert(out.cpu[d].max_khz == stock_khz[d][lo]);
				}
			}
		}
	}
	pkt[1] = OFFS_LOG_S + 40;
	for (a = 0; a < 16; ++a) {
		for (b = 0; b < 16; ++b) {
			for (n = 1; n < 100; ++n) {
				j10_set_log(data, start, a, 0, 15);
				j10_set_log(data + 5, start + n, b, 0, 15);
				j10_set_log(data + 10, start + 100, 0, 0, 15);
				assert(!DECODE(15) && out.count == 3 && out.last == start + 100);
				for (d = 0; d < 2; ++d) {
					u32 f0 = stock_khz[d][(a + 3 * d) % 16] / 1000;
					u32 f1 = stock_khz[d][(b + 3 * d) % 16] / 1000;
					u32 avg = (f0 * n + f1 * (100 - n)) / 100 * 1000;
					int idx;

					for (idx = 15; idx > 0 && stock_khz[d][idx] < avg; --idx)
						;
					assert(idx == out.cpu[d].index);
					++runs;
				}
			}
		}
	}
	assert(DECODE(14) == -EMSGSIZE && !out.count);
	assert(DECODE(16) == -EMSGSIZE && !out.count);
	pkt[1] = OFFS_LOG_S + 20;
	j10_set_log(data + 5, start, 1, 0, 15);
	assert(DECODE(10) == -EPROTO && !out.count);
	j10_set_log(data + 5, start - 1, 1, 0, 15);
	assert(DECODE(10) == -EPROTO && !out.count);
	j10_set_log(data + 5, ~0ULL, 1, 0, 15);
	assert(DECODE(10) == -ERANGE && !out.count);
	pkt[1] = pkt[0];
	assert(DECODE(0) == -ENODATA && !out.count);
	pkt[1] = OFFS_LOG_S + 79 * 20;
	for (a = 0; a < 80; ++a)
		j10_set_log(data + 5 * a, start + a, 6, 0, 15);
	assert(!DECODE(400) && out.count == 80 && out.cpu[0].index == 6 && out.cpu[1].index == 9);
	pkt[1] += 20;
	assert(DECODE(405) == -EOVERFLOW && !out.count);
#undef DECODE
	printf("PASS stock RX bitfields, 4096 limit ranges and OPPs, %u weighted comparisons, timestamp faults\n", runs);
}
