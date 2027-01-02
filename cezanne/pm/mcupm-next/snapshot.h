/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_MCUPM_SNAPSHOT_H
#define J10_MCUPM_SNAPSHOT_H

#include "j10-mcupm.h"
#include "j10-v1.h"

struct j10_mcdi {
	u32 ctrl, l3, buck, pll, wake_cpu;
	struct j10_mcupm_sample state;
};

struct j10_timesync {
	u64 tick, ts;
	u32 version;
	bool frozen;
};

/* Read each whitelist twice. Observe the gates on both sides of both
 * samples. Firmware does not expose a sequence number for MCDI.
 */
static inline int j10_stable_words(const struct j10_v1_ops *io, unsigned int box,
				   const u32 *slots, unsigned int count, u32 *words)
{
	unsigned int i;
	u32 any = 0;
	bool changed = false;
	int ret;

	if (box >= J10_NR_BOXES || !count || count > J10_V1_SLOTS)
		return -EINVAL;
	for (i = 0; i < count; i++)
		if (slots[i] >= J10_V1_SLOTS)
			return -EINVAL;
	ret = io->clock(io->priv);
	if (ret)
		return ret;
	for (i = 0; i < count; i++) {
		words[i] = io->read(io->priv, box, slots[i] * sizeof(u32));
		any |= words[i];
	}
	ret = io->clock(io->priv);
	if (ret)
		return ret;
	for (i = 0; i < count; i++)
		if (words[i] != io->read(io->priv, box, slots[i] * sizeof(u32)))
			changed = true;
	ret = io->clock(io->priv);
	if (ret)
		return ret;
	if (changed)
		return -EAGAIN;
	return any ? 0 : -ENODATA;
}

static inline int j10_read_mcdi(const struct j10_v1_ops *io, struct j10_mcdi *out)
{
	/* Skip AP_READY, shared with the MCDI TX payload. */
	static const u32 slots[] = { 4, 5, 6, 7, J10_TASK_SLOT, 12 };
	u32 w[sizeof(slots) / sizeof(*slots)];
	struct j10_mcupm_sample state;
	int ret;

	ret = j10_stable_words(io, J10_MCDI, slots, sizeof(w) / sizeof(*w), w);
	if (ret)
		return ret;
	if ((w[0] & ~0xfU) || w[1] > 1 || w[2] > 2 || w[3] > 2 || w[5] >= 8)
		return -EPROTO;
	ret = j10_decode_task(w[4], &state);
	if (ret)
		return ret;

	*out = (struct j10_mcdi) {
		.ctrl = w[0], .l3 = w[1], .buck = w[2], .pll = w[3],
		.state = state, .wake_cpu = w[5],
	};
	return 0;
}

static inline int j10_read_timesync(const struct j10_v1_ops *io, struct j10_timesync *out)
{
	/* MT6885 MCUPM suspend mailbox. Stock writer commits TS high last. */
	static const u32 slots[] = { 12, 13, 14, 15 };
	u32 w[sizeof(slots) / sizeof(*slots)];
	int ret;

	ret = j10_stable_words(io, 4, slots, sizeof(w) / sizeof(*w), w);
	if (ret)
		return ret;
	if ((w[0] ^ w[2]) & 0xf0000000U)
		return -EAGAIN;
	*out = (struct j10_timesync) {
		.tick = ((u64)(w[0] & 0x0fffffff) << 32) | w[1],
		.ts = ((u64)(w[2] & 0x0fffffff) << 32) | w[3],
		.version = (w[0] >> 28) & 7,
		.frozen = !!(w[0] >> 31),
	};
	return 0;
}

#endif
