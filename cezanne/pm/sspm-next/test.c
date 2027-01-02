// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
typedef uint32_t u32;
typedef uint64_t u64;
#include "cfg.h"

static u32 slots[32], writes, reads, guards, trip, unstable;
static const int sequence[] = { 0, 1, 3, 2 };
static struct { u32 base_ver; } timesync_cxt;
#define sys_timer_print(...) ((void)0)
#define mb() ((void)0)
static void sys_timer_mbox_write(unsigned int id, u32 val);
#include "stock.inc"
#include "board.inc"
_Static_assert(NUMS_MEM_ID == J10_BLOCKS && SHAREMBOX_NO_MCDI == 3 &&
	       MCDI_MBOX == 3 && SHAREMBOX_OFFSET_TIMESTAMP == 20, "stock layout");
_Static_assert(MCDI_MBOX_AVAIL_CPU_MASK == J10_AVAIL &&
	       MCDI_MBOX_CPU_CLUSTER_PWR_STAT == J10_POWER &&
	       MCDI_MBOX_ACTION_STAT == J10_ACTION &&
	       MCDI_MBOX_CLUSTER_0_CNT == J10_OFF0 && MCDI_MBOX_CLUSTER_1_CNT == J10_OFF1 &&
	       MCDI_MBOX_CPU_ISOLATION_MASK == J10_ISOLATE &&
	       MCDI_MBOX_PAUSE_ACK == J10_PAUSE_ACK && MCDI_MBOX_PENDING_ON_EVENT == J10_PENDING &&
	       MCDI_MBOX_AP_READY == J10_AP_READY, "stock slots");

static void sys_timer_mbox_write(unsigned int id, u32 val)
{
	assert(writes < 4 && (int)id == sequence[writes]);
	slots[SHAREMBOX_OFFSET_TIMESTAMP + id] = val;
	writes++;
}

static int check_clock(void *ctx)
{
	return ++guards == trip ? -EIO : 0;
}

static u32 get(void *ctx, unsigned int id)
{
	assert((id >= 7 && id <= 14) || id == 17 || (id >= 20 && id <= 23));
	reads++;
	return slots[id] ^ (unsigned int)(unstable == reads);
}

static int sample(struct j10_snapshot *s)
{
	struct j10_reader io = { NULL, check_clock, get };
	struct j10_snapshot original = *s;
	int ret;

	guards = reads = 0;
	ret = j10_snapshot_read(&io, s);
	if (ret)
		assert(!memcmp(&original, s, sizeof(original)));
	return ret;
}

static void layout(void)
{
	u32 offsets[J10_BLOCKS], total = 0;
	u64 start = 0x9f1f0000;
	assert(!j10_split(start, J10_POOL_SIZE, offsets));
	for (int i = 0; i < J10_BLOCKS; i++) {
		assert(offsets[i] == total && sspm_reserve_mblock[i].num == (u32)i);
		assert(j10_block_size[i] == sspm_reserve_mblock[i].size);
		total += j10_block_size[i];
	}
	assert(total <= J10_POOL_SIZE);
	printf("PASS 9 stock regions, used=%#x slack=%#x\n", total, J10_POOL_SIZE - total);
	for (u64 addr = 0x40000000; addr <= 0x9f6f0000; addr += 65536)
		assert(!j10_split(addr, J10_POOL_SIZE, offsets));
	assert(j10_split(start+1, J10_POOL_SIZE, offsets));
	assert(j10_split(0x3fff0000, J10_POOL_SIZE, offsets));
	assert(j10_split(0x9f700000, J10_POOL_SIZE, offsets));
	assert(j10_split(UINT64_MAX, J10_POOL_SIZE, offsets));
	assert(j10_split(start, J10_POOL_SIZE-1, offsets));
	assert(j10_split(start, J10_POOL_SIZE+1, offsets));
	assert(j10_split(0x7feb0000, 0x100000, offsets));
	for (unsigned int i = 0; i < J10_RANGES; i++) {
		u32 *r = &reg[i*4];
		assert(!r[0] && !r[2] && !j10_range(i, r[1], r[3]));
		assert(j10_range(i, r[1] + 4, r[3]));
		assert(j10_range(i, r[1], r[3] - 1));
		assert(j10_range(i, r[1] | (1ULL << 32), r[3]));
	}
	for (unsigned int i = 0; i < J10_IRQS; i++) {
		u32 *spec = &interrupts[i * 3];
		assert(!j10_irq(i, spec));
		for (int j = 0; j < 3; j++) {
			spec[j] ^= 1;
			assert(j10_irq(i, spec));
			spec[j] ^= 1;
		}
	}
	for (u32 i = 0; i < 256; i++)
		assert(!j10_clocks_running(i << 24, 0, 0) == (i < 128 && (i & 7) < 6));
	assert(j10_clocks_running(0, 1U << 15, 0));
	assert(j10_clocks_running(0, 1U << 17, 0));
	assert(j10_clocks_running(0, 0, 1U << 3));
	assert(j10_clocks_running(0, 0, 1U << 4));
	puts("PASS 17 resource ranges, 6 IRQs, 69 DT mutations, pool bounds and clock gates");
}

int main(void)
{
	struct j10_snapshot s = {};
	struct j10_cfg_status cfg;
	for (u32 raw = 0; raw < 65536; raw++) {
		assert(!j10_cfg_decode(raw, &cfg));
		assert(cfg.raw == raw && cfg.semaphore0 == !!(raw & (1U << 1)));
	}
	printf("PASS 65536 read-only cfg semaphore decodes\n");

	layout();
	assert(sample(&s) == -ENODATA);
	slots[J10_AVAIL] = 1;
	assert(!sample(&s) && !s.ap_ready);
	slots[J10_AP_READY] = 1;
	slots[J10_OFF0] = UINT32_MAX;
	slots[J10_OFF1] = 1234;
	slots[J10_AVAIL] = 255;
	for (u32 i = 0; i < 65536; i++) {
		u64 tick = (u64)(i * 40571U & 0x0fffffff) << 32 | (i * 65537U);
		u64 ts = tick ^ 0x0fffffffffffffffULL;

		timesync_cxt.base_ver = i & 7;
		writes = 0;
		sys_timer_timesync_update_sspm(i & 8, tick, ts);
		assert(writes == 4 && !sample(&s) && reads == 26 && guards == 3);
		assert((s.tick_h >> 28) == (i & 15) && (s.ts_h >> 28) == (i & 15));
		assert(j10_counter(s.tick_h, s.tick_l) == tick);
		assert(j10_counter(s.ts_h, s.ts_l) == ts);
		assert(s.ap_ready && s.off[0] == UINT32_MAX && s.off[1] == 1234 && s.avail == 255);
	}
	for (unstable = 1; unstable <= 26; unstable++)
		assert(sample(&s) == -EAGAIN);
	unstable = 0;
	for (trip = 1; trip <= 3; trip++)
		assert(sample(&s) == -EIO && reads == (trip - 1) * 13);
	trip = 0;
	for (u32 mask = 1; mask < 16; mask++) {
		slots[J10_TS_H] ^= mask << 28;
		assert(sample(&s) == -EAGAIN);
		slots[J10_TS_H] ^= mask << 28;
	}
	for (u32 id = 0; id < 32; id++) {
		u32 orig = slots[id];
		slots[id] = UINT32_MAX;
		if (id == J10_AVAIL || id == J10_ACTION || id == J10_AP_READY ||
		    id == J10_PAUSE_ACK || id == J10_ISOLATE)
			assert(sample(&s) == -ENODATA);
		slots[id] = orig;
	}
	puts("PASS 65536 stock timesync writes, 26 torn reads, 15 mismatched headers, 3 clock errors, empty mailbox, invalid MCDI fields");
}
