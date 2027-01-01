/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_NTC_H
#define J10_NTC_H

/* MT6885 J10, NCP15WF104F03RC. Table 7 in the MediaTek 4.14
 * thermal/common/thermal_zones/mtk_ts_bts.c, precise 40-90 C range.
 */
static const struct j10_point {
	int c, ohms;
} j10_curve[] = {
	{ -40, 4397119 }, { -35, 3088599 }, { -30, 2197225 }, { -25, 1581881 },
	{ -20, 1151037 }, { -15, 846579 }, { -10, 628988 }, { -5, 471632 },
	{ 0, 357012 }, { 5, 272500 }, { 10, 209710 }, { 15, 162651 },
	{ 20, 127080 }, { 25, 100000 }, { 30, 79222 }, { 35, 63167 },
	{ 40, 50677 }, { 41, 48528 }, { 42, 46482 }, { 43, 44533 },
	{ 44, 42675 }, { 45, 40904 }, { 46, 39213 }, { 47, 37601 },
	{ 48, 36063 }, { 49, 34595 }, { 50, 33195 }, { 51, 31859 },
	{ 52, 30584 }, { 53, 29366 }, { 54, 28203 }, { 55, 27091 },
	{ 56, 26028 }, { 57, 25013 }, { 58, 24042 }, { 59, 23113 },
	{ 60, 22224 }, { 61, 21374 }, { 62, 20560 }, { 63, 19782 },
	{ 64, 19036 }, { 65, 18322 }, { 66, 17640 }, { 67, 16986 },
	{ 68, 16360 }, { 69, 15759 }, { 70, 15184 }, { 71, 14631 },
	{ 72, 14100 }, { 73, 13591 }, { 74, 13103 }, { 75, 12635 },
	{ 76, 12187 }, { 77, 11756 }, { 78, 11343 }, { 79, 10946 },
	{ 80, 10565 }, { 81, 10199 }, { 82, 9847 }, { 83, 9509 },
	{ 84, 9184 }, { 85, 8872 }, { 86, 8572 }, { 87, 8283 },
	{ 88, 8005 }, { 89, 7738 }, { 90, 7481 }, { 95, 6337 },
	{ 100, 5384 }, { 105, 4594 }, { 110, 3934 }, { 115, 3380 },
	{ 120, 2916 }, { 125, 2522 },
};

static int j10_temperature(int mv, int *mc)
{
	const struct j10_point *lo, *hi;
	int r;
	unsigned int i;

	/* j10-auxadc already provides calibrated mV, full scale 1500 mV.
	 * Don't report shorts and saturated inputs as valid temperatures.
	 */
	if (mv <= 0 || mv >= 1499)
		return -ERANGE;
	r = 390000 * mv / (1800 - mv);
	if (r < j10_curve[ARRAY_SIZE(j10_curve) - 1].ohms ||
	    r > j10_curve[0].ohms)
		return -ERANGE;

	for (i = 1; i < ARRAY_SIZE(j10_curve); i++) {
		lo = &j10_curve[i - 1];
		hi = &j10_curve[i];
		if (r < hi->ohms)
			continue;
		/* Match J10 truncation to tenths before conversion to mC. */
		*mc = (((r - hi->ohms) * lo->c + (lo->ohms - r) * hi->c) *
		       10 / (lo->ohms - hi->ohms)) * 100;
		return 0;
	}
	return -ERANGE;
}
#endif
