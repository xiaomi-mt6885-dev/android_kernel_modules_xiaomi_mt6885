// SPDX-License-Identifier: GPL-2.0-only
/* Replay the actual GM30 command and each J10 power supply getter. */
#include <assert.h>
#include <errno.h>
#include <limits.h>

#define READ_ONCE(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define WRITE_ONCE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELAXED)

enum { POWER_SUPPLY_PROP_CYCLE_COUNT, FG_SET_BAT_CYCLES, FG_SET_NCAR };
static struct { int bat_cycle, bat_cycle_ncar; } gm;
union power_supply_propval { int intval; };

#include "get.inc"

static int cycles(union power_supply_propval *val)
{
	switch (POWER_SUPPLY_PROP_CYCLE_COUNT) {
#include "case.inc"
	}
	return -EINVAL;
}

static void command(int cmd, int input)
{
	struct request { int input; } req = { input }, *prcv = &req;

	switch (cmd) {
#include "set.inc"
	}
}

static void expect(int value)
{
	union power_supply_propval val = { .intval = -1234 };

	if (value < 0)
		assert(cycles(&val) == -ENODATA && val.intval == -1234);
	else
		assert(!cycles(&val) && val.intval == value);
}

int main(void)
{
#include "init.inc"
	expect(-1);
	command(FG_SET_BAT_CYCLES, -1);
	expect(-1);
	command(FG_SET_BAT_CYCLES, 0);
	expect(0);
	command(FG_SET_BAT_CYCLES, 362);
	expect(362);
	command(FG_SET_NCAR, -6137);
	assert(gm.bat_cycle_ncar == -6137);
	expect(362);
	command(FG_SET_BAT_CYCLES, INT_MIN);
	expect(362);
	command(FG_SET_BAT_CYCLES, 363);
	expect(363);
	command(FG_SET_BAT_CYCLES, 512);
	expect(512);
	command(FG_SET_BAT_CYCLES, INT_MAX);
	expect(INT_MAX);
	command(FG_SET_BAT_CYCLES, 0);
	expect(0);
	return 0;
}
