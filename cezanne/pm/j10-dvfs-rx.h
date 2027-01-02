/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_DVFS_RX_H
#define J10_DVFS_RX_H

#include "j10-dvfs.h"

struct j10_dvfs_report {
	u32 count;
	u64 first, last;
	struct {
		u8 opp, limit, base;
	} latest[3];	/* LL, L, CCI */
	struct {
		u8 index;
		u32 khz, min_khz, max_khz;
	} cpu[2];
};

/* Consume a stable, already copied notification from the asynchronous
 * path only. The owner supplies the exact records in chronological order
 * after splitting any CSRAM wrap. This function cannot classify ACKs.
 */
static inline int j10_dvfs_v1_decode(const struct j10_dvfs_tables *tables,
				     const u32 *packet, unsigned int words,
				     const u32 *records, unsigned int nwords,
				     struct j10_dvfs_report *out)
{
	struct j10_dvfs_report r = {};
	u64 sum[2] = {};
	unsigned int i, d;
	int n;

	if (!out)
		return -EINVAL;
	*out = r;
	if (!tables || !records)
		return -EINVAL;
	n = j10_dvfs_v1_log_count(packet, words);
	if (n <= 0)
		return n ?: -ENODATA;
	if (nwords != (unsigned int)n * 5)
		return -EMSGSIZE;
	r.count = n;
	for (i = 0; i < r.count; ++i) {
		const u32 *p = &records[i * 5];
		u64 t = (u64)p[1] << 32 | p[0];

		if (!i)
			r.first = t;
		else if (t <= r.last)
			return -EPROTO;
		for (d = 0; d < 3; ++d) {
			u32 log = p[2 + d];

			/* Stock weights the preceding OPP for the interval. */
			if (d < 2 && i) {
				u64 dt = t - r.last;
				u32 mhz = tables->pvt[d][r.latest[d].opp] & 0xffff;

				if (!mhz || dt > (~0ULL - sum[d]) / mhz)
					return -ERANGE;
				sum[d] += dt * mhz;
			}
			r.latest[d].limit = (log >> 4) & 15;
			r.latest[d].base = (log >> 8) & 15;
			r.latest[d].opp = (log >> 12) & 15;
			if (d < 2 && r.latest[d].limit > r.latest[d].base)
				return -EPROTO;
		}
		r.last = t;
	}

	for (d = 0; d < 2; ++d) {
		const u32 *p = tables->pvt[d];
		u8 limit = r.latest[d].limit, base = r.latest[d].base;
		int idx = r.latest[d].opp;

		if (n > 1) {
			/* Match 4.14's truncation to whole MHz before lookup. */
			u32 mhz = sum[d] / (r.last - r.first);

			idx = j10_dvfs_index(tables, d, mhz * 1000);
			if (idx < 0)
				return idx;
		}
		if (idx < limit)
			idx = limit;
		if (idx > base)
			idx = base;
		r.cpu[d].index = idx;
		r.cpu[d].khz = (p[idx] & 0xffff) * 1000;
		r.cpu[d].min_khz = (p[base] & 0xffff) * 1000;
		r.cpu[d].max_khz = (p[limit] & 0xffff) * 1000;
		if (!r.cpu[d].min_khz || r.cpu[d].khz < r.cpu[d].min_khz ||
		    r.cpu[d].khz > r.cpu[d].max_khz)
			return -ERANGE;
	}
	*out = r;
	return 0;
}

#endif
