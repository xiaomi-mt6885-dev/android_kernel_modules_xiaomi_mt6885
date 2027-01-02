// SPDX-License-Identifier: GPL-2.0-only
/* Compile the actual driver IRQ path with only the kernel primitives stubbed. */
#include <assert.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef unsigned long snd_pcm_uframes_t;
typedef int spinlock_t, wait_queue_head_t, irqreturn_t;
struct mutex { int dummy; };
#define BIT(x) (1U << (x))
#define __aligned(x) __attribute__((aligned(x)))
#define __iomem
#define IRQ_HANDLED 1
#define SNDRV_PCM_STREAM_PLAYBACK 0
#define SNDRV_PCM_STREAM_CAPTURE 1
#define readw_relaxed(p) (*(u16 *)(p))
#define writew_relaxed(v,p) (*(u16 *)(p) = (v))
#define readl_relaxed(p) (*(u32 *)(p))
#define writel_relaxed(v,p) (*(u32 *)(p) = (v))
#define readl(p) readl_relaxed(p)
#define writel(v,p) writel_relaxed(v,p)
#define spin_lock_irqsave(lock,flags) ((flags) = 0)
#define spin_unlock_irqrestore(lock,flags) ((void)(flags))
#define dev_warn(...)
#define wake_up_interruptible(x)
#define snd_pcm_period_elapsed(x) assert(x)
static int enabled, masked, updates, error;
#define disable_irq(id) do { assert(enabled); enabled = 0; } while (0)
#define enable_irq(id) do { assert(!enabled); enabled = 1; } while (0)
#define regmap_update_bits(r,off,mask,val) (updates++, masked = !!(val), error)
#include "host-irq.h"

static u8 ram[0x20000] __aligned(4);
static u32 rx = 0x18840000, tx = 0x1884fffc, ctl;
static struct mtk_btcvsd_snd_stream play, cap;
static struct mtk_btcvsd_snd bt = {
	.tx = &play, .rx = &cap, .irq_disabled = true, .conn_bt_cvsd_mask = BIT(11),
	.bt_reg_pkt_r = &rx, .bt_reg_pkt_w = &tx, .bt_reg_ctl = &ctl,
	.bt_sram_bank2_base = ram,
};

static void test_depth(void)
{
	assert(!mtk_btcvsd_snd_update_irq(&bt));
	assert(!updates && !enabled);
	play.state = BT_SCO_STATE_RUNNING;
	error = -EIO;
	assert(mtk_btcvsd_snd_update_irq(&bt) == -EIO && !enabled);
	error = 0;
	assert(!mtk_btcvsd_snd_update_irq(&bt) && enabled && !masked);
	cap.state = BT_SCO_STATE_RUNNING;
	assert(!mtk_btcvsd_snd_update_irq(&bt) && updates == 2);
	bt.bypass = true;
	assert(!mtk_btcvsd_snd_update_irq(&bt) && !enabled && masked);
	bt.bypass = false;
	assert(!mtk_btcvsd_snd_update_irq(&bt) && enabled && !masked);
	cap.state = BT_SCO_STATE_IDLE;
	assert(!mtk_btcvsd_snd_update_irq(&bt) && enabled);
	play.state = BT_SCO_STATE_IDLE;
	assert(!mtk_btcvsd_snd_update_irq(&bt) && !enabled && masked);
	assert(updates == 5);
}

static void run(unsigned int mode, unsigned int band, unsigned int codec,
		unsigned int mute, unsigned int seed)
{
	unsigned int len = btsco_packet_info[mode][0];
	unsigned int n = btsco_packet_info[mode][1];
	unsigned int step = (len + 3) & ~3U;
	bool ok = codec == 0 || codec == band + 1;
	u8 *dst = ram + (tx & 0xffff);

	memset(ram, 0x63, sizeof(ram));
	mtk_btcvsd_snd_tx_init(&bt);
	mtk_btcvsd_snd_rx_init(&bt);
	bt.band = band;
	play.state = cap.state = BT_SCO_STATE_RUNNING;
	play.mute = mute;
	play.trigger_start = 1;
	play.packet_r = seed % 18;
	play.packet_w = play.packet_r + len*n/60;
	cap.packet_r = cap.packet_w = seed % 64;
	for (unsigned int i = 0; i < n*len; i++) {
		ram[i/len*step + i%len] = i + seed;
		bt.tx_packet_buf[(play.packet_r * 60 + i) % BTCVSD_TX_BUF_SIZE] = 255 - i;
	}
	ctl = BIT(31) | (mode << 18) | (codec << 25) | 0x3ffff;
	assert(mtk_btcvsd_snd_irq_handler(1, &bt) == IRQ_HANDLED);
	assert(!(ctl & BIT(31)) && !!(ctl & BIT(23)) == !ok);
	assert(play.rw_cnt == ok && cap.rw_cnt == 1);
	assert((play.packet_r == play.packet_w) == ok);
	assert(cap.packet_w - cap.packet_r == n*len/30);
	for (unsigned int i = 0; i < n*len; i++) {
		unsigned int slot = ((cap.packet_r + i/30) % 64) * 32;
		u8 expected = !ok ? 0x63 : !mute ? 255-i : band ? table_msbc_silence[i] : 0xaa;

		assert(bt.rx_packet_buf[slot + i%30] == (u8)(i + seed));
		assert(bt.rx_packet_buf[slot + 30] == 1);
		assert(dst[i/len*step + i%len] == expected);
	}
	for (unsigned int i = 0; i < n; i++)
		for (unsigned int j = len; j < step; j++)
			assert(dst[i*step+j] == 0x63);
	assert(dst[-1] == 0x63 && dst[n*step] == 0x63);
}

int main(void)
{
	unsigned int tested = 0;
	test_depth();
	for (unsigned int m = 0; m < BT_SCO_CVSD_MAX; m++)
		for (unsigned int b = 0; b < 2; b++)
			for (unsigned int c = 0; c < 4; c++)
				for (unsigned int mute = 0; mute < 2; mute++)
					for (unsigned int seed = 0; seed < 64; seed++) {
						run(m,b,c,mute,seed);
						tested++;
					}

	play.state = cap.state = BT_SCO_STATE_LOOPBACK;
	ctl = BIT(31) | (1 << 18);
	mtk_btcvsd_snd_irq_handler(1, &bt);
	assert(!memcmp(ram, ram + 0xfffc, 180));
	tx = 0xdeadfeed;
	ctl = BIT(31);
	mtk_btcvsd_snd_irq_handler(1, &bt);
	assert(ctl == BIT(23));
	ctl = 0xdeadfeed;
	mtk_btcvsd_snd_irq_handler(1, &bt);
	assert(ctl == 0xdeadfeed);
	assert(!j10_sco_valid_addr(2, 60) && !j10_sco_valid_addr(1, 30));
	printf("BTCVSD mock IRQ %u duplex cases + loopback/sleep/IRQ gating OK\n", tested);
	return 0;
}
