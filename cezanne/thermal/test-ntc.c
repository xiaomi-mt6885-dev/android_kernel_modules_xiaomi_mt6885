// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#include "j10-ntc.h"

/* Stock 4.14 Table 7 with APPLY_PRECISE_NTC_TABLE. Keep the reference
 * independent of j10_curve so a typo in an unreachable cold point fails too.
 */
static const int stock_ohms[] = {
	4397119, 3088599, 2197225, 1581881, 1151037, 846579, 628988, 471632,
	357012, 272500, 209710, 162651, 127080, 100000, 79222, 63167,
	50677, 48528, 46482, 44533, 42675, 40904, 39213, 37601,
	36063, 34595, 33195, 31859, 30584, 29366, 28203, 27091,
	26028, 25013, 24042, 23113, 22224, 21374, 20560, 19782,
	19036, 18322, 17640, 16986, 16360, 15759, 15184, 14631,
	14100, 13591, 13103, 12635, 12187, 11756, 11343, 10946,
	10565, 10199, 9847, 9509, 9184, 8872, 8572, 8283,
	8005, 7738, 7481, 6337, 5384, 4594, 3934, 3380,
	2916, 2522,
};

static int stock_c(int i)
{
	if (i < 16)
		return -40 + 5 * i;
	if (i <= 66)
		return 40 + i - 16;
	return 90 + (i - 66) * 5;
}

static int stock_mc(int mv)
{
	long long r = 390000LL * mv / (1800 - mv);
	int i = ARRAY_SIZE(stock_ohms) - 1;
	long long span, numerator;

	/* Walk from the hot end. Truncate the combined signed temperature,
	 * not just the fractional step, to tenths of a degree.
	 */
	while (i > 1 && r > stock_ohms[i - 1])
		i--;
	span = stock_ohms[i - 1] - stock_ohms[i];
	numerator = stock_c(i) * span -
		(r - stock_ohms[i]) * (stock_c(i) - stock_c(i - 1));
	return (int)(10 * numerator / span) * 100;
}

static void reject(int mv)
{
	int mc = INT_MIN;

	assert(j10_temperature(mv, &mc) == -ERANGE);
	assert(mc == INT_MIN);
}

int main(void)
{
	int last = INT_MAX, mc = 0, mv;
	unsigned int i;

	_Static_assert(ARRAY_SIZE(j10_curve) == ARRAY_SIZE(stock_ohms),
		       "unexpected Table 7 length");
	for (i = 0; i < ARRAY_SIZE(stock_ohms); i++) {
		assert(j10_curve[i].c == stock_c(i));
		assert(j10_curve[i].ohms == stock_ohms[i]);
	}

	reject(INT_MIN);
	reject(-1);
	reject(1800);
	reject(INT_MAX);
	/* The driver consumes calibrated integer mV, not 12-bit codes.
	 * Every 0..1499 mV input is reachable from the 4096 ADC codes.
	 */
	for (mv = 0; mv <= 1500; mv++) {
		if (mv <= 11 || mv >= 1499) {
			reject(mv);
			continue;
		}
		assert(j10_temperature(mv, &mc) == 0);
		assert(mc == stock_mc(mv));
		assert(mc <= last);
		last = mc;
	}
	assert(!j10_temperature(12, &mc) && mc == 123700);
	assert(!j10_temperature(207, &mc) && mc == 40000);
	assert(!j10_temperature(367, &mc) && mc == 25000);
	assert(!j10_temperature(860, &mc) && mc == 0);
	assert(!j10_temperature(900, &mc) && mc == -1400);
	assert(!j10_temperature(1498, &mc) && mc == -27800);
	puts("PASS 74 stock NTC points, 0..1500 mV, monotonicity and invalid inputs");
	return 0;
}
