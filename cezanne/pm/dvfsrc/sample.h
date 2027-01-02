/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_DVFSRC_SAMPLE_H
#define J10_DVFSRC_SAMPLE_H

#include "constraints.h" /* Single source of J10 combined corners from pm/mmopp. */

enum j10_reg {
	J10_BASIC = 0x000, J10_LAST = 0xae4, J10_REC0 = 0xaf0,
	J10_LEVEL = 0xd44, J10_TARGET = 0xd48,
	J10_TOP = 0x110, J10_INFRA = 0x94,
};

#define J10_SIP 0xc2000226U
#define J10_FW_STATUS 5
#define J10_COUNT (sizeof(j10_corners) / sizeof(j10_corners[0]))

struct j10_state {
	u32 mask, opp, vcore, ddr;
};

struct j10_source {
	void *ctx;
	int (*check_status)(void *ctx);
	u32 (*read)(void *ctx, unsigned int reg);
};

static inline int j10_guard_values(unsigned long fw, u32 top, u32 infra)
{
	/* Unknown and negative SMC responses cannot authorize a read. */
	if (fw != 1)
		return -ENODEV;
	return (top & (1U << 15)) || (infra & (1U << 7)) ? -EAGAIN : 0;
}

static inline int j10_decode(u32 mask, struct j10_state *out)
{
	unsigned int i;

	if (!mask || mask & (mask - 1) || mask >= (1U << J10_COUNT))
		return -ENODATA;
	i = __builtin_ctz(mask);
	*out = (struct j10_state){ mask, i, j10_corners[i].vcore, j10_corners[i].ddr };
	return 0;
}

struct j10_frame {
	struct j10_state state;
	u32 control, last, record;
};

/* Stock programs pairs 0..15 at 0x100 and pairs 16..21 at 0xd4c.
 * Verify the active pair before interpreting a retained bootloader profile.
 */
static inline int j10_frame_read(const struct j10_source *io, struct j10_frame *f)
{
	static const u32 labels[] = {
		0x50436053, 0x40335042, 0x40314032, 0x30223023,
		0x30203021, 0x20122013, 0x20102011, 0x10021003,
		0x10001001, 0x00120013, 0x00100011,
	};
	unsigned int pair, offset;
	int ret;

	f->control = io->read(io->ctx, J10_BASIC);
	if ((f->control & 0x101) != 0x101 || (f->control & 0xc000))
		return -EAGAIN;
	if (io->read(io->ctx, J10_TARGET))
		return -EAGAIN;
	f->last = io->read(io->ctx, J10_LAST);
	if (f->last >= 8)
		return -ENODATA;
	f->record = io->read(io->ctx, J10_REC0 + f->last * 0x20);
	ret = j10_decode(io->read(io->ctx, J10_LEVEL), &f->state);
	if (ret)
		return ret;
	pair = f->state.opp / 2;
	offset = pair < 8 ? 0x100 + 4 * pair : 0xd4c + 4 * (pair - 8);
	if (pair >= sizeof(labels) / sizeof(labels[0]) || io->read(io->ctx, offset) != labels[pair])
		return -ENODATA;
	if (io->read(io->ctx, J10_TARGET) ||
	    io->read(io->ctx, J10_LAST) != f->last ||
	    io->read(io->ctx, J10_REC0 + f->last * 0x20) != f->record ||
	    io->read(io->ctx, J10_BASIC) != f->control)
		return -EAGAIN;
	return 0;
}

static inline int j10_sample(const struct j10_source *io, struct j10_state *out)
{
	struct j10_frame a, b;
	int ret;

	ret = io->check_status(io->ctx);
	if (!ret)
		ret = j10_frame_read(io, &a);
	if (!ret)
		ret = io->check_status(io->ctx);
	if (!ret)
		ret = j10_frame_read(io, &b);
	if (!ret)
		ret = io->check_status(io->ctx);
	if (ret)
		return ret;
	if (a.state.mask != b.state.mask || a.control != b.control ||
	    a.last != b.last || a.record != b.record)
		return -EAGAIN;
	*out = b.state;
	return 0;
}
#endif
