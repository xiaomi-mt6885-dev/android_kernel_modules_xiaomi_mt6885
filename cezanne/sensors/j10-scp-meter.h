/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SCP_METER_H
#define J10_SCP_METER_H

/* MT6885 clk-fmeter-mt6885.c ABIST AD_OSC_CK_2 and scp_dvfs.c. */
#define SCP_TRIM_MAX 0x7f
#define FM_MISC 0x140
#define FM_DEBUG 0x17c
#define FM_COUNT 0x224
#define FM_OSC2 36
#define OSC2_CON0 0x2c0
#define OSC2_CON1 0x2c4
#define OSC2_CON2 0x2c8

struct j10_meter {
	void __iomem *top, *analog, *clkctrl;
};

struct j10_osc_setting {
	u32 mhz, con0, con1, con2;
};

static const struct j10_osc_setting j10_osc[] = {
	{ 196, 0x5aeb40, 0x3002900, 0x43 },
	{ 280, 0x3ceb40, 0x2900, 0x43 },
	{ 360, 0x52eb40, 0x2900, 0x43 },
};

/* Reject an immediate completion twice. A stale count must never be
 * interpreted as a valid measurement. CLK26CALI_1 is a result register.
 */
static int j10_count(void __iomem *base, u32 *khz)
{
	void __iomem *ctrl = base + SCP_FM_CTRL;
	int attempt, elapsed;
	u32 count;

	for (attempt = 0; attempt < 2; attempt++) {
		writel(SCP_FM_ENABLE, ctrl);
		writel(SCP_FM_ENABLE | SCP_FM_TRIGGER, ctrl);
		if (!(readl(ctrl) & SCP_FM_TRIGGER)) {
			writel(0, ctrl);
			continue;
		}
		for (elapsed = 0; elapsed < 300; elapsed += 10) {
			udelay(10);
			if (readl(ctrl) & SCP_FM_TRIGGER)
				continue;
			count = readl(base + FM_COUNT) & 0xffff;
			*khz = (count * 26000 / 1024) * 4;
			return *khz ? 0 : -EIO;
		}
		return -ETIMEDOUT;
	}
	return -EIO;
}

static int j10_sample(struct j10_meter m, u32 trim, u32 *khz)
{
	void __iomem *con0 = m.analog + OSC2_CON0;
	u32 dbg, misc, val;
	int ret;

	if (readl(m.top + SCP_FM_CTRL))
		return -EBUSY;
	val = (readl(con0) & ~SCP_TRIM_MAX) | trim;
	writel(val, con0);
	udelay(50);
	if (readl(con0) != val)
		return -EIO;
	dbg = readl(m.top + FM_DEBUG);
	misc = readl(m.top + FM_MISC);
	writel((dbg & 0xffc0fffc) | (FM_OSC2 << 16), m.top + FM_DEBUG);
	writel((misc & 0x00ffffff) | (3 << 24), m.top + FM_MISC);
	ret = j10_count(m.top, khz);
	writel(0, m.top + SCP_FM_CTRL);
	writel(misc, m.top + FM_MISC);
	writel(dbg, m.top + FM_DEBUG);
	if (readl(m.top + SCP_FM_CTRL) || readl(m.top + FM_MISC) != misc ||
	    readl(m.top + FM_DEBUG) != dbg)
		return -EIO;
	return ret;
}

static u32 j10_delta(u32 a, u32 b)
{
	return a > b ? a - b : b - a;
}

static int j10_tune(struct j10_meter m, u32 target, u8 *trim)
{
	u32 left = 0, right = SCP_TRIM_MAX;
	u32 lo, hi, measured, selected;
	int ret;

	while (right - left > 1) {
		u32 mid = (left + right) / 2;

		ret = j10_sample(m, mid, &measured);
		if (ret)
			return ret;
		if (measured > target)
			right = mid;
		else
			left = mid;
	}
	ret = j10_sample(m, left, &lo);
	if (!ret)
		ret = j10_sample(m, right, &hi);
	if (ret)
		return ret;
	selected = j10_delta(lo, target) < j10_delta(hi, target) ? left : right;
	ret = j10_sample(m, selected, &measured);
	if (ret)
		return ret;
	if (!selected || j10_delta(measured, target) > target / 20)
		return -ERANGE;
	*trim = selected;
	return 0;
}

static void j10_update(void __iomem *reg, u32 mask, u32 value)
{
	writel((readl(reg) & ~mask) | (value & mask), reg);
}

/* scpreg is named for the original MT6885 register macros. */
static int j10_osc_off(struct j10_meter scpreg)
{
	j10_update(CLK_HIGH_CORE, BIT(HIGH_CORE_CG_BIT), 0);
	udelay(50);
	j10_update(CLK_ON_CTRL, BIT(HIGH_CORE_DIS_SUB_BIT), BIT(HIGH_CORE_DIS_SUB_BIT));
	udelay(50);
	if ((readl(CLK_HIGH_CORE) & BIT(HIGH_CORE_CG_BIT)) ||
	    !(readl(CLK_ON_CTRL) & BIT(HIGH_CORE_DIS_SUB_BIT)))
		return -EIO;
	return 0;
}

static int j10_osc_on(struct j10_meter scpreg)
{
	j10_update(CLK_ENABLE, BIT(CLK_HIGH_EN_BIT), BIT(CLK_HIGH_EN_BIT));
	j10_update(CLK_ON_CTRL, BIT(HIGH_CORE_DIS_SUB_BIT), 0);
	udelay(150);
	j10_update(CLK_HIGH_CORE, BIT(HIGH_CORE_CG_BIT), BIT(HIGH_CORE_CG_BIT));
	udelay(50);
	if (!(readl(CLK_ENABLE) & BIT(CLK_HIGH_EN_BIT)) ||
	    (readl(CLK_ON_CTRL) & BIT(HIGH_CORE_DIS_SUB_BIT)) ||
	    !(readl(CLK_HIGH_CORE) & BIT(HIGH_CORE_CG_BIT)))
		return -EIO;
	return 0;
}

/* Called only while the two cores are in reset, with the reference live
 * and an external owner holding both TOP frequency meter and ULPOSC2.
 * Never change a clock that is already in use.
 */
static int j10_measure(struct j10_meter scpreg, u8 *trims)
{
	void __iomem *a = scpreg.analog;
	u32 old0, old1, old2, on;
	u8 result[ARRAY_SIZE(j10_osc)];
	int i, ret = 0;

	if (readl(scpreg.top + SCP_FM_CTRL) ||
	    (readl(CLK_SW_SEL) & ((CLK_SW_SEL_O_ULPOSC_CORE |
				   CLK_SW_SEL_O_ULPOSC_PERI) << CLK_SW_SEL_O_BIT)) ||
	    (readl(CLK_ENABLE) & (BIT(CLK_HIGH_EN_BIT) | BIT(CLK_HIGH_CG_BIT))) ||
	    (readl(CLK_HIGH_CORE) & BIT(HIGH_CORE_CG_BIT)))
		return -EBUSY;
	on = readl(CLK_ON_CTRL);
	if (on & (BIT(HIGH_AO_BIT) | BIT(HIGH_CG_AO_BIT) |
		  BIT(HIGH_CORE_AO_BIT) | BIT(HIGH_CORE_CG_AO_BIT)))
		return -EBUSY;
	old0 = readl(a + OSC2_CON0);
	old1 = readl(a + OSC2_CON1);
	old2 = readl(a + OSC2_CON2);
	for (i = 0; i < ARRAY_SIZE(j10_osc); i++) {
		const struct j10_osc_setting *cfg = &j10_osc[i];

		ret = j10_osc_off(scpreg);
		if (ret)
			break;
		writel(cfg->con0, a + OSC2_CON0);
		writel(cfg->con1, a + OSC2_CON1);
		writel(cfg->con2, a + OSC2_CON2);
		if (readl(a + OSC2_CON0) != cfg->con0 ||
		    readl(a + OSC2_CON1) != cfg->con1 ||
		    readl(a + OSC2_CON2) != cfg->con2) {
			ret = -EIO;
			break;
		}
		ret = j10_osc_on(scpreg);
		if (ret)
			break;
		ret = j10_tune(scpreg, cfg->mhz * 1000, &result[i]);
		if (ret)
			break;
	}
	if (j10_osc_off(scpreg) && j10_osc_off(scpreg))
		return -EIO;
	writel(old0, a + OSC2_CON0);
	writel(old1, a + OSC2_CON1);
	writel(old2, a + OSC2_CON2);
	j10_update(CLK_ENABLE, BIT(CLK_HIGH_EN_BIT), 0);
	j10_update(CLK_ON_CTRL, BIT(HIGH_CORE_DIS_SUB_BIT), on);
	if (readl(a + OSC2_CON0) != old0 || readl(a + OSC2_CON1) != old1 ||
	    readl(a + OSC2_CON2) != old2 || (readl(CLK_HIGH_CORE) & BIT(HIGH_CORE_CG_BIT)) ||
	    (readl(CLK_ENABLE) & BIT(CLK_HIGH_EN_BIT)) ||
	    ((readl(CLK_ON_CTRL) ^ on) & BIT(HIGH_CORE_DIS_SUB_BIT)))
		return -EIO;
	if (!ret)
		memcpy(trims, result, sizeof(result));
	return ret;
}
#endif
