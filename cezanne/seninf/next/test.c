// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include "j10-sen-abi.h"
#include "rx-abi.h"

#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define BIT(i) (1u << (i))
#define CAM_LARBS 13
#define CAM_SEN BIT(8)
enum { SEN, CG, TOP };
struct sen {
	unsigned int top[1024], gate, words, writes, tries, wait, pulse, result;
	unsigned int cfg, gate_bit, fail_write;
	bool ready, fail_second, stuck, change_sel, no_start, retry, changed, lose_cg;
};
static struct sen state;
static unsigned int rd(struct sen *, int, unsigned int);
static void wr(struct sen *, int, unsigned int, unsigned int);
static int ready(struct sen *s) { return s->ready ? 0 : -EHOSTDOWN; }
static void udelay(int us) { assert(us == 10); }
static void usleep_range(int min, int max)
{
	assert(min == 5000 && max == 5500 && state.words == 82);
	if (state.fail_second)
		state.ready = false;
	if (state.lose_cg)
		state.gate = CAM_SEN;
}
#include "rx.h"

#define REG(s, off) ((s)->top[(off) / 4])
static unsigned int rd(struct sen *s, int block, unsigned int off)
{
	assert(!(off & 3));
	if (block == SEN) {
		unsigned int round = s->words++ / 82;
		unsigned int addr = off % 4096;

		assert(s->ready && !s->gate && off < 0x8000 && round < 2);
		if (off == 0x410)
			return s->changed && round ? 1 : 0xe000;
		if (off == 0x4a0 || off == 0x4a8)
			return 0;
		assert(off == 0x10 || off == 0x14 || off == 0x404 || off == 0x408 ||
		       (off >= 0x508 && off <= 0x5a8 && (off & 15) == 8) ||
		       addr == 0x200 || addr == 0x210 || addr == 0xa00 || addr == 0xac8 ||
		       addr == 0xadc || addr == 0xd00 || addr == 0xd18 || addr == 0xd30);
		return (round << 20) | off;
	}
	if (block == CG) {
		assert(!off && s->ready);
		return s->gate;
	}
	assert(block == TOP && off < 0x1000);
	if (off == RX_CAL && REG(s, RX_CAL) == 0x1010 && !s->stuck) {
		if (s->no_start || (s->retry && s->tries == 1) || s->wait++ >= 2) {
			REG(s, RX_CAL) = 0x1000;
			if (s->change_sel)
				REG(s, s->cfg) ^= 1u;
		}
	}
	if (off == RX_RESULT) {
		assert(s->wait >= 2 && REG(s, RX_CAL) == 0x1000);
		return 0xbeef0000u | s->result;
	}
	return REG(s, off);
}

static void wr(struct sen *s, int block, unsigned int off, unsigned int v)
{
	assert(block == TOP && (off == RX_CAL || off == RX_DBG || off == RX_MISC));
	if (++s->writes == s->fail_write)
		return;
	if (off == RX_CAL && v == 0x1010) {
		assert(REG(s, RX_DBG) == ((0x4422aab0 & ~RX_DBG_MASK) | (s->pulse << 8) | 1));
		assert(REG(s, RX_MISC) == 0x03654321);
		s->tries++;
		s->wait = 0;
	}
	REG(s, off) = v;
}

static void receiver_test(void)
{
	struct rx_pair pair;
	struct sen *s = &state;
	*s = (struct sen){ .ready = true };
	assert(sizeof(pair) == 656 && !rx_sample_pair(s, &pair));
	assert(s->words == 164 && !s->writes);
	for (unsigned int n = 0; n < 2; n++) {
		const struct rx_sample *p = &pair.snap[n];
		for (unsigned int i = 0; i < RX_PORTS; i++) {
			const struct rx_port *r = &p->port[i];
			unsigned int base = (n << 20) + i * 4096;
			assert(r->ctrl == base + 0x200 && r->csi_ctrl == base + 0x210);
			assert(r->enable == base + 0xa00 && r->irq == base + 0xac8);
			assert(r->packets == base + 0xadc && r->mux == base + 0xd00);
			assert(r->mux_irq == base + 0xd18 && r->size == base + 0xd30);
		}
		for (unsigned int i = 0; i < 11; i++)
			assert(p->check[i] == (n << 20) + 0x508 + 16 * i);
	}
	*s = (struct sen){};
	assert(rx_sample_pair(s, &pair) == -EHOSTDOWN && !s->words);
	*s = (struct sen){ .ready = true, .gate = CAM_LARBS };
	assert(rx_sample_pair(s, &pair) == -EHOSTDOWN && !s->words);
	*s = (struct sen){ .ready = true, .fail_second = true };
	assert(rx_sample_pair(s, &pair) == -EHOSTDOWN && s->words == 82);
	*s = (struct sen){ .ready = true, .lose_cg = true };
	assert(rx_sample_pair(s, &pair) == -EHOSTDOWN && s->words == 82);
	*s = (struct sen){ .ready = true, .changed = true };
	assert(rx_sample_pair(s, &pair) == -EIO && !s->writes);
	puts("PASS 2x82 receiver registers, all 8 channels, lost power/gate and MUX drift");
}

static void start(struct sen *s, unsigned int id)
{
	*s = (struct sen){ .result = 6144, .pulse = id, .cfg = 0x030 };
	REG(s, RX_DBG) = 0x4422aab0;
	REG(s, RX_MISC) = 0x87654321;
}

static void restored(struct sen *s)
{
	assert(REG(s, RX_DBG) == 0x4422aab0 && REG(s, RX_MISC) == 0x87654321);
	assert(!REG(s, RX_CAL));
}

int main(void)
{
	struct sen *s = &state;
	unsigned int khz, accepted = 0;
	bool fault = false;

	receiver_test();
	assert(SEN_ISP_CLK == 0xc0047350 && SEN_CSI_CLK == 0xc0047355);
	for (unsigned int id = 0; id < 256; id++) {
		bool valid = id == 11 || id == 43 || (id >= 23 && id <= 26) ||
			     id == 62 || id == 63;
		start(s, id);
		khz = ~0u;
		int ret = rx_meter(s, id, &khz, &fault);
		if (valid) {
			assert(!ret && khz == 624000 && s->tries == 1);
			const struct rx_clock *clk = NULL;
			for (unsigned int n = 0; n < ARRAY_SIZE(rx_clocks); n++)
				if (rx_clocks[n].id == id)
					clk = &rx_clocks[n];
			assert(clk);
			start(s, id);
			REG(s, clk->cfg) = BIT(clk->gate);
			assert(!rx_meter(s, id, &khz, &fault) && !khz && !s->writes);
			accepted++;
		} else {
			assert(ret == -EOPNOTSUPP && khz == ~0u && !s->writes);
		}
		restored(s);
	}
	assert(accepted == 8);
	for (unsigned int count = 1; count <= 65535; count++) {
		start(s, 43);
		s->result = count;
		assert(!rx_meter(s, 43, &khz, &fault));
		assert(khz == (unsigned int)((26000ull * count / 1024) * 4));
		restored(s);
	}
	start(s, 11);
	s->retry = true;
	assert(!rx_meter(s, 11, &khz, &fault) && s->tries == 2 && khz == 624000);
	restored(s);
	start(s, 11);
	REG(s, RX_CAL) = 0x1000;
	assert(rx_meter(s, 11, &khz, &fault) == -EBUSY && !s->writes);
	for (int mode = 0; mode < 6; mode++) {
		start(s, 11);
		khz = 777;
		switch (mode) {
		case 0: s->stuck = true; break;
		case 1: s->no_start = true; break;
		case 2: s->result = 0; break;
		case 3: s->change_sel = true; break;
		case 4: s->fail_write = 1; break;
		case 5: s->fail_write = 2; break;
		}
		assert(rx_meter(s, 11, &khz, &fault) == (mode == 0 ? -ETIMEDOUT : -EIO));
		assert(khz == 777 && !fault);
		restored(s);
	}
	for (unsigned int fail = 5; fail <= 7; fail++) {
		fault = false;
		start(s, 11);
		s->fail_write = fail;
		assert(rx_meter(s, 11, &khz, &fault) == -EIO && fault);
		start(s, 11);
		assert(rx_meter(s, 11, &khz, &fault) == -EIO && !s->writes);
	}
	puts("PASS 8 clock IDs, gate handling, 65535 counts, timeout, retry, restore failures");
	return 0;
}
