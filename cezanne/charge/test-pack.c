// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

typedef int64_t s64;
#define READ_ONCE(x) (x)
#define div_s64(x, d) ((s64)(x) / (d))

struct mtk_battery {
	bool is_probe_done, disableGM30, bat_plug_out;
	struct {
		bool active;
		int quse_tb1, ui_soc;
	} algo;
};

#include "pack.inc"

static void test_quse(void)
{
	struct mtk_battery gm = { .is_probe_done = true, .algo.active = true };
	int value = -1;

	assert(j10_charge_uah(NULL, true, &value) == -ENODATA);
	assert(j10_charge_uah(&gm, true, &value) == -ENODATA);
	gm.algo.quse_tb1 = INT_MAX;
	assert(j10_charge_uah(&gm, true, &value) == -ENODATA);
	gm.algo.quse_tb1 = 43965;
	gm.algo.active = false;
	assert(j10_charge_uah(&gm, true, &value) == -ENODATA);
	gm.algo.active = true;
	gm.is_probe_done = false;
	assert(j10_charge_uah(&gm, true, &value) == -ENODATA);
	gm.is_probe_done = true;
	gm.disableGM30 = true;
	assert(j10_charge_uah(&gm, true, &value) == -ENODATA);
	gm.disableGM30 = false;
	gm.bat_plug_out = true;
	assert(j10_charge_uah(&gm, true, &value) == -ENODATA);
	gm.bat_plug_out = false;
	gm.algo.ui_soc = -1;
	assert(j10_charge_uah(&gm, false, &value) == -ENODATA);
	gm.algo.ui_soc = 10001;
	assert(j10_charge_uah(&gm, false, &value) == -ENODATA);
	assert(value == -1);
	for (int q = 3000; q <= 50000; q += 47) {
		int last = 0;

		gm.algo.quse_tb1 = q;
		assert(!j10_charge_uah(&gm, true, &value) && value == q * 100);
		for (int soc = 0; soc <= 10000; soc++) {
			gm.algo.ui_soc = soc;
			assert(!j10_charge_uah(&gm, false, &value));
			assert(value >= last && value <= q * 100);
			assert(value * 100 - q * soc >= -49 && value * 100 - q * soc <= 50);
			last = value;
		}
		assert(value == q * 100);
	}
	puts("PASS full and remaining charge at 1001 Quse values and 10001 UI readings");
}

int main(void)
{
	test_quse();
}
