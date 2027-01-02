/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SCO_H
#define J10_SCO_H

/* J10 MT6885 uses the low 16 bits of each controller buffer address. */
static inline bool j10_sco_valid_addr(u32 addr, unsigned int len)
{
	if (addr == 0xdeadfeed || addr == 0xffffffff)
		return false;
	return !(addr & (len % 4 ? 1 : 3));
}

static inline bool j10_sco_codec_matches(u32 ctl, unsigned int band)
{
	unsigned int codec = (ctl >> 25) & 3;

	return codec == 0 || codec == band + 1;
}

/* MT6885 keeps TX_UNDERFLOW out of BT_CVSD_CLEAR. */
static inline u32 j10_sco_ack(u32 ctl, bool written)
{
	if (!written)
		ctl |= BT_CVSD_TX_UNDERFLOW;
	return ctl & ~(BT_CVSD_TX_NREADY | BT_CVSD_RX_READY |
		       BT_CVSD_RX_OVERFLOW | BT_CVSD_INTERRUPT);
}

/* 10/30/90-byte packets have a 16-bit hole at the end of each block. */
static inline void j10_sco_transfer(bool from_bt, void __iomem *sram, u8 *buf,
				    unsigned int len, unsigned int num)
{
	unsigned int i, j;

	for (i = 0; i < num; i++) {
		if (len % 4) {
			for (j = 0; j < len; j += 2) {
				if (from_bt)
					*(u16 *)(buf + j) = readw_relaxed(sram + j);
				else
					writew_relaxed(*(u16 *)(buf + j), sram + j);
			}
		} else {
			for (j = 0; j < len; j += 4) {
				if (from_bt)
					*(u32 *)(buf + j) = readl_relaxed(sram + j);
				else
					writel_relaxed(*(u32 *)(buf + j), sram + j);
			}
		}
		sram += (len + 3) & ~3U;
		buf += len;
	}
}

#endif
