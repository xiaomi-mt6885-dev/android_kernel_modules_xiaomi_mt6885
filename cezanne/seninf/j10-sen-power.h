/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Xiaomi J10. The clock and power selectors observed on the live 080
 * handoff are preconditions. No writes to MDP, DIS, RAW, PLL or TOP clocks.
 * See stock/drivers/clk/mediatek/clk-mt6885-pg.c, spm_mtcmos_ctrl_cam()
 * and enable_subsys_hwcg(). Shared with the fault-injection test.
 */
#ifndef J10_SEN_POWER_H
#define J10_SEN_POWER_H

#define CAM_PWR 0x35c
#define CAM_MASK 0x111fu
#define CAM_OFF 0x1112u
#define CAM_ON 0x000du
#define PG_CAM BIT(23)
#define PG_RAW (BIT(24) | BIT(25) | BIT(26))
#define PG_PARENT (BIT(19) | BIT(20))
#define CAM_LARBS 0x0du
#define CAM_SEN BIT(8)

enum block { SPM, TOP, INFRA, PLL, CG, SEN, NBLOCKS };
struct sen;
static unsigned int rd(struct sen *s, enum block b, unsigned int reg);
static void wr(struct sen *s, enum block b, unsigned int reg, unsigned int value);
static int wait_mask(struct sen *s, enum block b, unsigned int reg,
		     unsigned int mask, unsigned int expect);

struct protect {
	unsigned int en, set, ack, mask;
};

/* Hardware requires the first two acknowledgements before the second pair. */
static const struct protect cam_prot[] = {
	{ 0x710, 0x714, 0x724, BIT(1) },
	{ 0x2d0, 0x2d4, 0x2ec, 0x15 },
	{ 0x250, 0x2a8, 0x258, BIT(22) },
	{ 0x2d0, 0x2d4, 0x2ec, 0x2a },
};

static bool sen_parents(struct sen *s)
{
	/* CLK_CFG_1 MDP on TVDPLL, DIS on MAINPLL/4, CAM on
	 * UNIVPLL/4, four SENINF on UNIVPLL/6, all ungated.
	 */
	return (rd(s, SPM, 0x16c) & (PG_PARENT | PG_RAW)) == PG_PARENT &&
	       (rd(s, SPM, 0x170) & (PG_PARENT | PG_RAW)) == PG_PARENT &&
	       (rd(s, SPM, 0x34c) & CAM_MASK) == CAM_ON &&
	       (rd(s, SPM, 0x350) & CAM_MASK) == CAM_ON &&
	       (rd(s, TOP, 0x020) & 0x8f8f) == 0x0808 &&
	       (rd(s, TOP, 0x030) & 0x008f0000) == 0x00030000 &&
	       (rd(s, TOP, 0x0b0) & 0x87870000) == 0x05050000 &&
	       (rd(s, TOP, 0x0c0) & 0x8787) == 0x0505 &&
	       (rd(s, PLL, 0x308) & 0x800001) == 0x800001 &&
	       (rd(s, PLL, 0x30c) & 0x073fffff) == (96u << 14) &&
	       (rd(s, PLL, 0x314) & 3) == 1 &&
	       (rd(s, PLL, 0x340) & 1) && (rd(s, PLL, 0x34c) & 3) == 1 &&
	       (rd(s, PLL, 0x380) & 1) && (rd(s, PLL, 0x38c) & 3) == 1 &&
	       !(rd(s, INFRA, 0x220) & (BIT(6) | BIT(10) | BIT(23))) &&
	       !(rd(s, INFRA, 0xbb4) & (BIT(20) | BIT(21))) &&
	       !(rd(s, INFRA, 0xdc8) & 0xbd7) &&
	       !(rd(s, INFRA, 0x2d0) & 0xffffd7c0u);
}

static bool sen_domain(struct sen *s, bool on)
{
	unsigned int want = on ? PG_CAM : 0;

	return (rd(s, SPM, 0x16c) & PG_CAM) == want &&
	       (rd(s, SPM, 0x170) & PG_CAM) == want &&
	       (rd(s, SPM, CAM_PWR) & CAM_MASK) == (on ? CAM_ON : CAM_OFF);
}

static bool unprotected(struct sen *s)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(cam_prot); i++)
		if (rd(s, INFRA, cam_prot[i].en) & cam_prot[i].mask)
			return false;
	return true;
}

static int preflight(struct sen *s)
{
	if (!sen_parents(s))
		return -EHOSTDOWN;
	if (!sen_domain(s, false) || !unprotected(s) ||
	    (rd(s, INFRA, 0x710) & BIT(0)) ||
	    !(rd(s, INFRA, 0x724) & BIT(0)))
		return -EBUSY;
	return 0;
}

/* On the LK handoff EN is clear, STA1 has the isolated master's idle
 * bits. Do not write any bits which were already set by a different
 * owner. Release in the order specified for CAM, not the assertion order.
 */
static int clear_ours(struct sen *s, unsigned int count)
{
	static const unsigned char order[] = { 2, 3, 0, 1 };
	unsigned int j;
	int ret = 0;

	for (j = 0; j < ARRAY_SIZE(order); j++) {
		const struct protect *p = &cam_prot[order[j]];

		if (order[j] >= count)
			continue;
		wr(s, INFRA, p->set + 4, p->mask);
		if (wait_mask(s, INFRA, p->en, p->mask, 0)) {
			/* W1C is idempotent. Always report the first timeout. */
			wr(s, INFRA, p->set + 4, p->mask);
			wait_mask(s, INFRA, p->en, p->mask, 0);
			ret = -ETIMEDOUT;
		}
	}
	return ret;
}

static void update_cam(struct sen *s, unsigned int clear, unsigned int set)
{
	wr(s, SPM, CAM_PWR, (rd(s, SPM, CAM_PWR) & ~clear) | set);
}

static int wait_power(struct sen *s, bool on)
{
	unsigned int bit = on ? PG_CAM : 0;
	int ret = wait_mask(s, SPM, 0x16c, PG_CAM, bit);

	return ret ?: wait_mask(s, SPM, 0x170, PG_CAM, bit);
}

static int drop_power(struct sen *s)
{
	update_cam(s, BIT(2), 0);
	update_cam(s, BIT(3), 0);
	return wait_power(s, false) ?: (sen_domain(s, false) ? 0 : -EIO);
}

/* Never remove power unless the four protection handshakes and the
 * SRAM acknowledgement have succeeded. A failure is terminal for the
 * caller until it has checked that the original handoff was recovered.
 */
static int sen_down(struct sen *s)
{
	unsigned int i;
	int ret;

	if (!sen_parents(s) || !unprotected(s) ||
	    ((rd(s, SPM, CAM_PWR) & 0x1f) != CAM_ON) ||
	    !(rd(s, SPM, 0x16c) & rd(s, SPM, 0x170) & PG_CAM))
		return -EBUSY;
	wr(s, SPM, 0, 0x0b160001);
	for (i = 0; i < ARRAY_SIZE(cam_prot); i++) {
		const struct protect *p = &cam_prot[i];

		wr(s, INFRA, p->set, p->mask);
		ret = wait_mask(s, INFRA, p->en, p->mask, p->mask);
		if (!ret)
			ret = wait_mask(s, INFRA, p->ack, p->mask, p->mask);
		if (ret) {
			clear_ours(s, i + 1);
			return ret;
		}
	}
	update_cam(s, 0, BIT(8));
	ret = wait_mask(s, SPM, CAM_PWR, 0x1100, 0x1100);
	if (ret) {
		update_cam(s, BIT(8), 0);
		if (!wait_mask(s, SPM, CAM_PWR, 0x1100, 0))
			clear_ours(s, i);
		return ret;
	}
	update_cam(s, 0, BIT(1));
	update_cam(s, 0, BIT(4));
	update_cam(s, BIT(0), 0);
	ret = wait_mask(s, SPM, CAM_PWR, CAM_MASK, CAM_OFF | BIT(2) | BIT(3));
	if (ret)
		return ret;
	ret = drop_power(s);
	if (ret && !sen_domain(s, false))
		return ret; /* Uncertain power: leave protection in place. */
	return clear_ours(s, i) ?: ret ?: preflight(s);
}

static int ready(struct sen *s)
{
	if (!sen_parents(s) || !sen_domain(s, true) || !unprotected(s))
		return -EHOSTDOWN;
	/* On J10 STA1_2 reads 7 -> 6 -> 7 for OFF -> ON -> OFF.
	 * BIT(1) is the stock SET/ACK mask, not a deassertion handshake.
	 * Observe the idle transition on BIT(0) but never write it.
	 */
	return wait_mask(s, INFRA, 0x710, BIT(0) | BIT(1), 0) ?:
	       wait_mask(s, INFRA, 0x724, BIT(0), 0) ?:
	       wait_mask(s, INFRA, 0x258, BIT(22), 0) ?:
	       wait_mask(s, INFRA, 0x2ec, 0x3f, 0);
}

static int sen_up(struct sen *s)
{
	int ret = preflight(s);

	if (ret)
		return ret;
	wr(s, SPM, 0, 0x0b160001);
	update_cam(s, 0, BIT(2));
	update_cam(s, 0, BIT(3));
	ret = wait_power(s, true);
	if (ret) {
		drop_power(s); /* Reset held, SRAM off, still isolated. */
		return ret;
	}
	update_cam(s, BIT(4), 0);
	update_cam(s, BIT(1), 0);
	update_cam(s, 0, BIT(0));
	update_cam(s, BIT(8), 0);
	ret = wait_mask(s, SPM, CAM_PWR, CAM_MASK, CAM_ON);
	/* Follow the four ordered releases after SRAM ACK on MT6885.
	 * Do not clear requests asserted by someone else mid-flight.
	 */
	if (!ret)
		ret = unprotected(s) ? clear_ours(s, ARRAY_SIZE(cam_prot)) : -EBUSY;
	if (ret)
		sen_down(s);
	return ret;
}

static int sen_gates(struct sen *s)
{
	int ret = ready(s);

	if (ret)
		return ret;
	wr(s, CG, 8, CAM_LARBS);
	ret = wait_mask(s, CG, 0, CAM_LARBS, 0);
	if (ret)
		return ret;
	wr(s, CG, 8, CAM_SEN);
	return wait_mask(s, CG, 0, CAM_LARBS | CAM_SEN, 0);
}

static int sen_disable(struct sen *s)
{
	int ret = ready(s);

	if (ret)
		return ret;
	wr(s, CG, 4, CAM_SEN);
	/* LARB clocks stay on through bus protection per MT6885. */
	return wait_mask(s, CG, 0, CAM_SEN, CAM_SEN);
}

#endif
