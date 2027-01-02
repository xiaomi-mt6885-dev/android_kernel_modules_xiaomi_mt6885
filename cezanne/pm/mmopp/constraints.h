/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_MM_CONSTRAINTS_H
#define J10_MM_CONSTRAINTS_H

#include <linux/errno.h>
#include "j10-mmopp.h"

struct j10_mm_tables {
	u32 khz[J10_MM_COUNT][J10_MM_STEPS];
	u8 source[J10_MM_COUNT][J10_MM_STEPS];
	u32 uv[J10_MM_STEPS];
};

struct j10_mm_limits {
	s32 floor[J10_MM_COUNT], cap[J10_MM_COUNT];
};

/* Original TOPCKGEN clock IDs in the J10 mmdvfs_pmqos list. */
static const u8 j10_top[] = {
	5, 6, 11, 7, 8, 56, 57, 10, 9, 12,
	76, 106, 98, 102, 126, 77, 97, 101, 123, 116, 121, 85, 37,
};

static inline int j10_mm_row(struct j10_mm_tables *t, unsigned int d,
			     unsigned int step, const u32 *row)
{
	/* The last clock is TOP_MUX_DP, not a parent PLL. The DT unit is
	 * integer MHz, including fractional dividers rounded down by stock.
	 */
	static const u32 mhz[] = {
		546, 416, 312, 249, 594, 273, 624, 499, 392, 343, 458, 364,
	};
	u32 src = row[3];

	if (d >= J10_MM_COUNT || step >= J10_MM_STEPS || row[1] != 1 ||
	    row[2] != d || src < J10_MM_COUNT ||
	    src - J10_MM_COUNT >= sizeof(mhz) / sizeof(*mhz) ||
	    row[0] != mhz[src - J10_MM_COUNT] ||
	    (step && row[0] * 1000 >= t->khz[d][step - 1]))
		return -EINVAL;
	t->khz[d][step] = row[0] * 1000;
	t->source[d][step] = j10_top[src];
	return 0;
}

/* Ordinary J10 user build only, no DOE, QEA or aging overrides. */
static inline void j10_mm_bin(struct j10_mm_tables *t, u32 word134)
{
	u32 code = word134 & 7;
	u32 add = (code > 2 ? 2 : code) * 25000;

	t->uv[0] = 725000;
	t->uv[1] = 650000 + add;
	t->uv[2] = 600000 + add;
	t->uv[3] = 575000 + add;
}

/* DVFSRC v3 helio-dvfsrc-opp-mt6885.c, ordered by stock combined OPP.
 * A high DDR speed can require a faster VCORE corner than MM alone.
 */
static const struct j10_corner {
	u8 vcore, ddr;
} j10_corners[] = {
	{0, 0}, {0, 1}, {1, 1}, {0, 2}, {1, 2}, {2, 2},
	{0, 3}, {1, 3}, {2, 3}, {3, 3}, {0, 4}, {1, 4},
	{2, 4}, {3, 4}, {0, 5}, {1, 5}, {2, 5}, {3, 5},
	{0, 6}, {1, 6}, {2, 6}, {3, 6},
};

static inline int j10_mm_solve(const struct j10_mm_tables *t,
				const struct j10_mm_limits *limits, unsigned int ddr,
				struct j10_mmopp_plan *out)
{
	struct j10_mmopp_plan p = {};
	int s, c, d;

	if (!out)
		return -EINVAL;
	*out = p;
	if (!t || !limits || ddr > J10_DDR_UNREQ)
		return -EINVAL;
	for (d = 0; d < J10_MM_COUNT; ++d) {
		if (limits->floor[d] < 0 || limits->cap[d] < 0)
			return -EINVAL;
		p.mm_requested |= limits->floor[d] > 0;
	}
	/* All ten muxes change together. A cap on one domain can conflict
	 * with an otherwise valid request on an entirely different one.
	 */
	for (s = J10_MM_STEPS - 1; s >= 0; --s) {
		for (d = 0; d < J10_MM_COUNT; ++d) {
			u32 khz = t->khz[d][s];

			if (khz < (u32)limits->floor[d] || khz > (u32)limits->cap[d])
				break;
		}
		if (d == J10_MM_COUNT)
			break;
	}
	if (s < 0)
		return -ERANGE;
	p.step = s;
	p.ddr_requested = ddr != J10_DDR_UNREQ;
	for (c = sizeof(j10_corners) / sizeof(*j10_corners) - 1; c >= 0; --c)
		if (j10_corners[c].ddr <= ddr && j10_corners[c].vcore <= s)
			break;
	if (c < 0)
		return -ERANGE;
	p.dvfsrc_opp = c;
	p.vcore_opp = j10_corners[c].vcore;
	p.ddr_opp = j10_corners[c].ddr;
	p.vcore_uv = t->uv[p.vcore_opp];
	for (d = 0; d < J10_MM_COUNT; ++d) {
		p.khz[d] = t->khz[d][s];
		p.mux_id[d] = j10_top[d];
		p.source_id[d] = t->source[d][s];
	}
	*out = p;
	return 0;
}
#endif
