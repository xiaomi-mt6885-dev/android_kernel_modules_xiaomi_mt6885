/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_DVFS_H
#define J10_DVFS_H

#include <linux/errno.h>
#include <linux/types.h>

/* Two separate stock CSRAM payloads, starting at +0x10 and +0xfa0.
 * The fourth bank is unused apart from its terminator. These arrays
 * are not adjacent in hardware. Never copy this struct into a device.
 */
struct j10_dvfs_tables {
	u32 pvt[4][36];
	u8 cci[2][16][16];
};

/* Samples in PROC1, SRAM1, PROC2, SRAM2 order. The active supply owner
 * must check both enable and hardware DA status around each read. A negative
 * result is an errno. Do not substitute an RG value for a missing DA sample.
 */
struct j10_rail {
	int enabled, on, uv;
};

struct j10_rails {
	struct j10_rail proc1, sram1, proc2, sram2;
};

/* A dry run of the stock command layout. The three INIT_VOLT_SETTING
 * payloads depend on fresh measurements after INIT_PTBL completion.
 * Never submit this structure as a batch or replay cached samples.
 */
struct j10_v1_plan {
	u32 ptbl[4], voltage[3][4], init[4];
};

int j10_dvfs_v1_plan(const struct j10_rails *first,
		     const struct j10_rails *second, struct j10_v1_plan *plan);

/* Return the count of complete log records in a four-word RX notification.
 * A failure is never proof that a packet is a synchronous ACK.
 */
int j10_dvfs_v1_log_count(const u32 *packet, unsigned int words);

/* Build into ordinary RAM only. Nothing is usable on failure. */
int j10_dvfs_prepare(struct j10_dvfs_tables *tables);

/* Equivalent to cpufreq_v1 _search_available_freq_idx(..., RELATION_L)
 * for an initialized table. CCI is firmware-controlled.
 */
static inline int j10_dvfs_index(const struct j10_dvfs_tables *tables,
				unsigned int cluster, unsigned int khz)
{
	int i;

	if (!tables || cluster >= 2 || !khz)
		return -EINVAL;
	for (i = 15; i >= 0; --i)
		if ((tables->pvt[cluster][i] & 0xffff) * 1000 >= khz)
			return i;
	return -ERANGE;
}

#endif
