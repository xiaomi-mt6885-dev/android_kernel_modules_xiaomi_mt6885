/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_LVTS_H
#define J10_LVTS_H

/* MT6885 LVTS V4, see thermal/mt6885/src/mtk_lvts_tc.c in the 4.14 tree.
 * The two register banks are separated by unrelated peripherals.
 */
#define J10_LVTS_MCU_OFF 0x26d000
#define J10_LVTS_STRIDE 0x100
#define J10_LVTS_ENABLE 0x00
#define J10_LVTS_PAUSE 0x3c
#define J10_LVTS_SELECT 0x40
#define J10_LVTS_SCALE 0x48
#define J10_LVTS_ID 0x4c
#define J10_LVTS_EDATA 0x54
#define J10_LVTS_MSR 0x90
#define J10_LVTS_CLKEN 0xe4

/* TC1/2 big, TC3 little, TC4 APU, TC5 GPU, TC6 infra/cam, TC7 modem. */
static const u8 j10_lvts_count[] = { 2, 2, 4, 2, 2, 2, 3 };

static inline u32 j10_lvts_offset(unsigned int tc)
{
	return tc < 3 ? J10_LVTS_MCU_OFF + tc * J10_LVTS_STRIDE :
			(tc - 3) * J10_LVTS_STRIDE;
}

/* The LK devinfo is a little-endian array with a leading word count.
 * Use index 116's upper byte as in LVTS_ADDRESS_INDEX_1. An empty tag
 * must not silently select a nominal calibration.
 */
static inline int j10_lvts_golden(const u8 *tag, int len)
{
	if (!tag || len < 118 * 4 || (len & 3) ||
	    get_unaligned_le32(tag) != (u32)(len / 4 - 1))
		return -EINVAL;
	if (!tag[117 * 4 + 3] || tag[117 * 4 + 3] == 0xff)
		return -ENODATA;
	return tag[117 * 4 + 3];
}

static inline int j10_lvts_temp(u32 msr, int golden, int *mc)
{
	u32 raw = msr & 0xffff;
	int temp;

	if (golden < 1 || golden >= 0xff)
		return -EINVAL;
	if (!(msr & 0x10000) || !raw || raw == 0xffff)
		return -ENODATA;

	/* Match the original arithmetic shift for a negative coefficient. */
	temp = (int)((-252500LL * raw) >> 14) + golden * 500 + 252500;
	if (temp < -40000 || temp > 150000)
		return -ERANGE;
	*mc = temp;
	return 0;
}

struct j10_lvts_io {
	void *priv;
	int (*check_clock)(void *priv);
	u32 (*read)(void *priv, unsigned int tc, unsigned int off);
};

static inline int j10_lvts_active(const struct j10_lvts_io *io, unsigned int tc)
{
	void *p = io->priv;
	u32 enabled = 0x200 | ((1U << j10_lvts_count[tc]) - 1);
	int ret = io->check_clock(p);

	if (ret)
		return ret;
	if (io->read(p, tc, J10_LVTS_CLKEN) != 1 ||
	    (io->read(p, tc, J10_LVTS_ID) & 0xff) != 0x81 + tc ||
	    io->read(p, tc, J10_LVTS_SELECT) != 0x13121110 ||
	    io->read(p, tc, J10_LVTS_SCALE) != 0x300 ||
	    io->read(p, tc, J10_LVTS_ENABLE) != enabled)
		return -ENODATA;
	if (io->read(p, tc, J10_LVTS_PAUSE) & 0x10e)
		return -EAGAIN;
	return 0;
}

/* Report a maximum only when every point in the group is available. */
static inline int j10_lvts_hottest(const struct j10_lvts_io *io, u32 mask,
				    int golden, int *mc)
{
	unsigned int tc, point;
	int ret, temp, hottest = -40001;

	if (!mask || mask >= (1U << ARRAY_SIZE(j10_lvts_count)))
		return -EINVAL;
	for (tc = 0; tc < ARRAY_SIZE(j10_lvts_count); ++tc) {
		if (!(mask & (1U << tc)))
			continue;
		ret = j10_lvts_active(io, tc);
		if (ret)
			return ret;
		for (point = 0; point < j10_lvts_count[tc]; ++point) {
			u32 cal = io->read(io->priv, tc, J10_LVTS_EDATA + 4 * point);
			u32 msr;

			if (!cal || cal >= 0xffffff)
				return -ENODATA;
			msr = io->read(io->priv, tc, J10_LVTS_MSR + 4 * point);
			ret = j10_lvts_temp(msr, golden, &temp);
			if (ret)
				return ret;
			if (temp > hottest)
				hottest = temp;
		}
		ret = j10_lvts_active(io, tc);
		if (ret)
			return ret;
	}
	*mc = hottest;
	return 0;
}

#endif
