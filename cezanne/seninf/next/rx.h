/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_RX_H
#define J10_RX_H

/* The readable words below are those in mt6885's common/v1_1/seninf.c
 * seninf_dump_reg(). Do not consume pending interrupts via its W1C writes.
 */
static int rx_sample_once(struct sen *s, struct rx_sample *p)
{
	unsigned int i;
	int ret;

	ret = ready(s);
	if (ret)
		return ret;
	if (rd(s, CG, 0) & (CAM_LARBS | CAM_SEN))
		return -EHOSTDOWN;

	p->top_mux[0] = rd(s, SEN, 0x10);
	p->top_mux[1] = rd(s, SEN, 0x14);
	p->cam_mux[0] = rd(s, SEN, 0x404);
	p->cam_mux[1] = rd(s, SEN, 0x408);
	p->enable = rd(s, SEN, SEN_MUX_EN);
	p->irq_enable = rd(s, SEN, SEN_MUX_AUX);
	p->irq = rd(s, SEN, SEN_MUX_AUX2);
	for (i = 0; i < ARRAY_SIZE(p->check); i++)
		p->check[i] = rd(s, SEN, 0x508 + 16 * i);

	for (i = 0; i < RX_PORTS; i++) {
		struct rx_port *r = &p->port[i];
		unsigned int base = 4096 * i;

		r->ctrl = rd(s, SEN, base + 0x200);
		r->csi_ctrl = rd(s, SEN, base + 0x210);
		r->enable = rd(s, SEN, base + 0xa00);
		r->irq = rd(s, SEN, base + 0xac8);
		r->packets = rd(s, SEN, base + 0xadc);
		r->mux = rd(s, SEN, base + 0xd00);
		r->mux_irq = rd(s, SEN, base + 0xd18);
		r->size = rd(s, SEN, base + 0xd30);
	}
	/* Publish only the established idle CAM handoff. */
	if (p->enable != (SEN_MUX_RESET & ~SEN_MUX_MASK) || p->irq_enable || p->irq)
		return -EIO;
	return 0;
}

static int rx_sample_pair(struct sen *s, struct rx_pair *out)
{
	int ret = rx_sample_once(s, &out->snap[0]);

	if (ret)
		return ret;
	usleep_range(5000, 5500);
	return rx_sample_once(s, &out->snap[1]);
}

/* CKGEN ids and gate bits used by J10 SeninfDrvImp::dumpClk(). These IDs
 * are not the consecutive TOP clock provider indices in the DT.
 */
struct rx_clock {
	unsigned int id, cfg, gate;
};
static const struct rx_clock rx_clocks[] = {
	{ 11, 0x030, 23 }, { 43, 0x0b0, 23 },
	{ 23, 0x060, 23 }, { 24, 0x060, 31 }, { 25, 0x070, 7 },
	{ 26, 0x070, 15 }, { 62, 0x100, 15 }, { 63, 0x100, 23 },
};

#define RX_MISC		0x140
#define RX_DBG		0x17c
#define RX_CAL		0x220
#define RX_RESULT	0x224
#define RX_DBG_MASK	0x3f03u
#define RX_DIV_MASK	0xff000000u

/* Serialized by the caller, with the three meter regions reserved. */
static int rx_meter(struct sen *s, unsigned int id, unsigned int *khz, bool *fault)
{
	const struct rx_clock *clk = NULL;
	unsigned int i, before, dbg, misc, sel, div, ret_count = 0;
	int ret = -EIO;

	for (i = 0; i < ARRAY_SIZE(rx_clocks); i++)
		if (rx_clocks[i].id == id)
			clk = &rx_clocks[i];
	if (!clk)
		return -EOPNOTSUPP;
	if (*fault)
		return -EIO;

	before = rd(s, TOP, clk->cfg);
	if (before & BIT(clk->gate)) {
		/* The 4.14 ABI reports zero for a powered-down clock only. */
		*khz = 0;
		return 0;
	}
	if (rd(s, TOP, RX_CAL))
		return -EBUSY;
	dbg = rd(s, TOP, RX_DBG);
	misc = rd(s, TOP, RX_MISC);
	sel = (dbg & ~RX_DBG_MASK) | (id << 8) | 1;
	div = (misc & ~RX_DIV_MASK) | (3u << 24);
	if (rd(s, TOP, RX_CAL) || rd(s, TOP, RX_DBG) != dbg || rd(s, TOP, RX_MISC) != misc)
		return -EBUSY;
	wr(s, TOP, RX_DBG, sel);
	wr(s, TOP, RX_MISC, div);
	if (rd(s, TOP, RX_DBG) != sel || rd(s, TOP, RX_MISC) != div)
		goto restore;
	for (i = 0; i < 2; i++) {
		unsigned int n;

		wr(s, TOP, RX_CAL, 0x1000);
		wr(s, TOP, RX_CAL, 0x1010);
		for (n = 0; n < 31; n++) {
			if (!(rd(s, TOP, RX_CAL) & 0x10))
				break;
			udelay(10);
		}
		/* No observed start can be a stale result. Retry it once. */
		if (n && n < 31)
			ret_count = rd(s, TOP, RX_RESULT) & 0xffff;
		wr(s, TOP, RX_CAL, 0);
		if (rd(s, TOP, RX_CAL))
			goto restore;
		if (n >= 31) {
			ret = -ETIMEDOUT;
			goto restore;
		}
		if (n)
			break;
	}
	if (ret_count && rd(s, TOP, RX_DBG) == sel && rd(s, TOP, RX_MISC) == div &&
	    rd(s, TOP, clk->cfg) == before)
		ret = 0;

restore:
	wr(s, TOP, RX_DBG, dbg);
	wr(s, TOP, RX_MISC, misc);
	if (rd(s, TOP, RX_CAL) || rd(s, TOP, RX_DBG) != dbg || rd(s, TOP, RX_MISC) != misc) {
		*fault = true;
		return -EIO;
	}
	if (!ret)
		*khz = (ret_count * 26000u / 1024u) * 4u;
	return ret;
}
#endif
