// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#include "j10-charger-temp.h"

/* Reference in stock ntc_table units (tenths of a degree and ohms). */
static const struct {
	int decic, ohms;
} stock[] = {
	{ -400, 195652 }, { -350, 148171 }, { -300, 113347 }, { -250, 87559 },
	{ -200, 68237 }, { -150, 53650 }, { -100, 42506 }, { -50, 33892 },
	{ 0, 27219 }, { 50, 22021 }, { 100, 17926 }, { 150, 14674 },
	{ 200, 12081 }, { 250, 10000 }, { 300, 8315 }, { 350, 6948 },
	{ 400, 5833 }, { 450, 4917 }, { 500, 4161 }, { 550, 3535 },
	{ 600, 3014 }, { 650, 2586 }, { 700, 2228 }, { 750, 1925 },
	{ 800, 1669 }, { 850, 1452 }, { 900, 1268 }, { 950, 1110 },
	{ 1000, 974 }, { 1050, 858 }, { 1100, 758 }, { 1150, 672 },
	{ 1200, 596 }, { 1250, 531 },
};

static int stock_connector(int raw)
{
	long long mv = raw * 5LL / 4;
	long long r = 3900 * mv / (1800 - mv);
	int i = ARRAY_SIZE(stock) - 1;
	long long span, num;

	while (i > 1 && stock[i - 1].ohms < r)
		i--;
	span = stock[i - 1].ohms - stock[i].ohms;
	num = stock[i].decic * span -
	      (r - stock[i].ohms) * (stock[i].decic - stock[i - 1].decic);
	return (int)(num / span) * 100;
}

static void reject(int (*convert)(int, int *), int raw)
{
	int mc = INT_MIN;

	assert(convert(raw, &mc) == -ERANGE);
	assert(mc == INT_MIN);
}

int main(void)
{
	static const int bad[] = { INT_MIN, -1, 65536, INT_MAX };
	int last_ts = INT_MAX, last_jc = INT_MIN, raw, mc;
	unsigned int i;

	_Static_assert(ARRAY_SIZE(stock) == ARRAY_SIZE(j10_connector_ohms),
		       "wrong connector NTC table length");
	for (i = 0; i < ARRAY_SIZE(stock); i++)
		assert(j10_connector_ohms[i] == stock[i].ohms);
	for (i = 0; i < ARRAY_SIZE(bad); i++) {
		reject(j10_connector_mc, bad[i]);
		reject(j10_junction_mc, bad[i]);
	}
	for (raw = 0; raw <= 0xffff; raw++) {
		if (raw < 173 || raw > 1411) {
			reject(j10_connector_mc, raw);
		} else {
			assert(!j10_connector_mc(raw, &mc));
			assert(mc == stock_connector(raw));
			assert(mc <= last_ts);
			last_ts = mc;
		}
		if (raw < 38 || raw > 219) {
			reject(j10_junction_mc, raw);
		} else {
			assert(!j10_junction_mc(raw, &mc));
			assert(mc == (raw * 21 - 1600) / 20 * 1000);
			assert(mc >= last_jc);
			last_jc = mc;
		}
	}
	assert(!j10_connector_mc(173, &mc) && mc == 125000);
	assert(!j10_connector_mc(1036, &mc) && mc == 25000);
	assert(!j10_connector_mc(1411, &mc) && mc == -38900);
	assert(!j10_junction_mc(38, &mc) && mc == -40000);
	assert(!j10_junction_mc(100, &mc) && mc == 25000);
	assert(!j10_junction_mc(219, &mc) && mc == 149000);
	puts("PASS MT6360 TS and TEMP_JC, 34 NTC points, all 16-bit codes and faults");
	return 0;
}
