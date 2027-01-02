/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SSPM_LAYOUT_H
#define J10_SSPM_LAYOUT_H

/* MT6885, CONFIG_MTK_MET_MEM_ALLOC=n, CONFIG_MTK_GMO_RAM_OPTIMIZE=n.
 * Keep the logger and MET blocks even though this driver never maps them.
 */
static const u32 j10_block_size[] = {
	0x100100, 0x300, 0xc00, 0x1800, 0x1000, 0x1800, 0x800000, 0x9000, 0x1000
};
#define J10_POOL_SIZE 0x910000
#define J10_BLOCKS 9
#define J10_RANGES 17
#define J10_IRQS 6

static inline int j10_split(u64 start, u64 len, u32 *offset)
{
	u32 pos = 0;
	unsigned int i;

	if (len != J10_POOL_SIZE || start < 0x40000000 ||
	    start > 0xa0000000 - J10_POOL_SIZE || (start & 0xffff))
		return -EINVAL;
	for (i = 0; i < J10_BLOCKS; i++) {
		if (j10_block_size[i] > len - pos)
			return -ERANGE;
		offset[i] = pos;
		pos += j10_block_size[i];
	}
	return 0;
}

static inline int j10_range(unsigned int id, u64 address, u64 size)
{
	unsigned int base, bytes;

	if (id >= J10_RANGES)
		return -EINVAL;
	if (id < 2) {
		base = id ? 0x10440000 : 0x10400000;
		bytes = id ? 0x10000 : 0x28000;
	} else {
		unsigned int box = (id - 2) / 3, part = (id - 2) % 3;

		base = 0x10450000 + box * 0x10000;
		if (part)
			base += 0x1000 + 4 * (part - 1);
		bytes = part ? 4 : 0x100;
	}
	return base == address && bytes == size ? 0 : -EINVAL;
}

static inline int j10_irq(unsigned int id, const u32 *spec)
{
	return id < J10_IRQS && !spec[0] && spec[1] == (id ? 243 + id : 241) &&
	       spec[2] == 4 ? 0 : -EINVAL;
}

static inline int j10_clocks_running(u32 top, u32 infra2, u32 infra3)
{
	if ((top & (1U << 31)) || (infra2 & ((1U << 15) | (1U << 17))) ||
	    (infra3 & ((1U << 3) | (1U << 4))))
		return -EAGAIN;
	return ((top >> 24) & 7) < 6 ? 0 : -ENODATA;
}

/* Shared mailbox 3 only. Do not read pin data or interrupt mirrors. */
enum j10_slot {
	J10_AVAIL = 7, J10_POWER, J10_ACTION, J10_OFF0, J10_OFF1,
	J10_ISOLATE, J10_PAUSE_ACK, J10_PENDING, J10_AP_READY = 17,
	J10_TICK_H = 20, J10_TICK_L, J10_TS_H, J10_TS_L,
};

struct j10_snapshot {
	u32 avail, power, action, off[2], isolate, pause_ack, pending, ap_ready;
	u32 tick_h, tick_l, ts_h, ts_l;
};

struct j10_reader {
	void *ctx;
	int (*check_clock)(void *ctx);
	u32 (*read)(void *ctx, unsigned int word);
};

static inline void j10_read_once(const struct j10_reader *io, struct j10_snapshot *s)
{
	s->avail = io->read(io->ctx, J10_AVAIL);
	s->power = io->read(io->ctx, J10_POWER);
	s->action = io->read(io->ctx, J10_ACTION);
	s->off[0] = io->read(io->ctx, J10_OFF0);
	s->off[1] = io->read(io->ctx, J10_OFF1);
	s->isolate = io->read(io->ctx, J10_ISOLATE);
	s->pause_ack = io->read(io->ctx, J10_PAUSE_ACK);
	s->pending = io->read(io->ctx, J10_PENDING);
	s->ap_ready = io->read(io->ctx, J10_AP_READY);
	/* Writer order is tick high/low then timestamp low/high. */
	s->tick_h = io->read(io->ctx, J10_TICK_H);
	s->tick_l = io->read(io->ctx, J10_TICK_L);
	s->ts_l = io->read(io->ctx, J10_TS_L);
	s->ts_h = io->read(io->ctx, J10_TS_H);
}

static inline u64 j10_counter(u32 hi, u32 lo)
{
	return ((u64)(hi & 0x0fffffff) << 32) | lo;
}

static inline int j10_snapshot_read(const struct j10_reader *io, struct j10_snapshot *result)
{
	struct j10_snapshot a = {}, b = {};
	static const struct j10_snapshot empty;
	int ret;

	ret = io->check_clock(io->ctx);
	if (ret)
		return ret;
	j10_read_once(io, &a);
	ret = io->check_clock(io->ctx);
	if (ret)
		return ret;
	j10_read_once(io, &b);
	ret = io->check_clock(io->ctx);
	if (ret)
		return ret;
	if (memcmp(&a, &b, sizeof(a)) || ((b.tick_h ^ b.ts_h) >> 28))
		return -EAGAIN;
	if (!memcmp(&b, &empty, sizeof(b)) || b.ap_ready > 1 || b.pause_ack > 1 || b.action > 3 ||
	    ((b.avail | b.isolate) & ~0xffU))
		return -ENODATA;
	*result = b;
	return 0;
}
#endif
