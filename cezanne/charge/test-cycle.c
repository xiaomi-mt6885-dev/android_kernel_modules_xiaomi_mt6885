// SPDX-License-Identifier: GPL-2.0-only
/* Host harness for the actual CYCLE_COUNT case extracted by test-cycle.py. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { POWER_SUPPLY_PROP_CYCLE_COUNT, QMAX_DESIGN };

struct mtk_battery {
	int bat_cycle, design;
	bool bat_plug_out;
};

struct mtk_battery_manager {
	struct mtk_battery *gm1, *gm2;
};

union power_supply_propval {
	int intval;
};

static const char *board;

static bool of_machine_is_compatible(const char *name)
{
	return !strcmp(board, name);
}

static int bm_update_psy_property(struct mtk_battery *gm, int prop)
{
	assert(strcmp(board, "xiaomi,cezanne"));
	assert(prop == QMAX_DESIGN && !gm->bat_plug_out);
	return gm->design;
}

static int read_cycles(struct mtk_battery_manager *bm,
		       union power_supply_propval *val)
{
	int ret = 0, qmax = 0, cycle = 0;

	switch (POWER_SUPPLY_PROP_CYCLE_COUNT) {
#include "cycle.inc"
	}
	return ret;
}

int main(void)
{
	struct mtk_battery first = { .bat_cycle = 0, .design = 3000 };
	struct mtk_battery second = { .bat_cycle = 512, .design = 1000 };
	struct mtk_battery_manager bm = {};
	union power_supply_propval val = { .intval = -1234 };

	board = "xiaomi,cezanne";
	assert(read_cycles(&bm, &val) == -ENODATA && val.intval == -1234);
	bm.gm1 = &first;
	assert(read_cycles(&bm, &val) == -ENODATA && val.intval == -1234);
	first.bat_cycle = 362;
	bm.gm2 = &second;
	assert(read_cycles(&bm, &val) == -ENODATA && val.intval == -1234);

	/* Preserve the existing weighted (bat_cycle + 1) for other boards. */
	board = "xiaomi,cannon";
	assert(!read_cycles(&bm, &val) && val.intval == 400);
	second.bat_plug_out = true;
	assert(!read_cycles(&bm, &val) && val.intval == 363);
	bm.gm1 = NULL;
	second.bat_plug_out = false;
	assert(!read_cycles(&bm, &val) && val.intval == 513);
	puts("PASS J10 returns ENODATA without reading Qmax or changing the result");
	puts("PASS non-J10 weighted, unplugged and second-only gauges");
	return 0;
}
