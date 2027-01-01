// SPDX-License-Identifier: GPL-2.0-only
/* Host harness for the actual CYCLE_COUNT case extracted by test-cycle.py. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdbool.h>
#include "history.h"
#include <stdio.h>
#include <string.h>

enum { POWER_SUPPLY_PROP_CYCLE_COUNT, QMAX_DESIGN };

typedef int64_t s64;
typedef uint8_t u8;
#define div_s64(a, b) ((s64)(a) / (b))
#define READ_ONCE(a) (a)
#define DEFAULT_R_FG 50
#define IS_ERR_OR_NULL(x) (!(x))
#define dev_info(dev, ...) do { if (0) printf(__VA_ARGS__); } while (0)
struct mtk_gauge {
	struct mtk_battery *gm;
	struct j10_history j10_history;
	bool ops_lock;
	struct { int r_fg_value; bool is_bat_plugout, rtc_invalid; u8 gspare3_reg; } hw_status;
};
struct power_supply { struct mtk_gauge *gauge; };
struct device { struct power_supply *psy; };
struct device_attribute;

struct mtk_battery {
	struct mtk_gauge *gauge;
	struct mtk_battery_manager *bm;
	struct { int car_tune_value; } fg_cust_data;
	struct { bool active; } algo;
	bool is_probe_done, disableGM30;
	int bat_cycle, design;
	bool bat_plug_out;
};

struct mtk_battery_manager {
	struct mtk_battery *gm1, *gm2;
	struct { struct power_supply *psy; } bs_data;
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

static int kstrtoint(const char *str, int base, int *val)
{
	char *end;
	long n = strtol(str, &end, base);

	if (str == end || *end || n < INT_MIN || n > INT_MAX || strpbrk(str, "\t\r "))
		return -EINVAL;
	*val = n;
	return 0;
}

static void mutex_lock(bool *v) { assert(!*v); *v = true; }
static void mutex_unlock(bool *v) { assert(*v); *v = false; }
static struct power_supply *dev_get_drvdata(struct device *dev) { return dev->psy; }
static struct mtk_gauge *power_supply_get_drvdata(struct power_supply *psy) { return psy->gauge; }
static int ncar, error, changes, samples;
static void power_supply_changed(struct power_supply *psy)
{
	assert(!psy->gauge->ops_lock);
	changes++;
}
static int j10_read_ncar(struct mtk_gauge *gauge, int *value)
{
	assert(gauge->ops_lock);
	samples++;
	if (error)
		return error;
	*value = ncar;
	return 0;
}

#include "rtc.h"
#include "history.inc"

static int read_cycles(struct mtk_battery_manager *bm,
		       union power_supply_propval *val)
{
	int ret = 0, qmax = 0, cycle = 0;

	switch (POWER_SUPPLY_PROP_CYCLE_COUNT) {
#include "cycle.inc"
	}
	return ret;
}

static void replay(struct mtk_battery_manager *bm)
{
	struct mtk_battery *gm = bm->gm1;
	struct mtk_gauge g = { .gm = gm, .hw_status = { .r_fg_value = DEFAULT_R_FG, .gspare3_reg = 0x9b } };
	struct power_supply psy = { .gauge = &g };
	struct device dev = { .psy = &psy };
	union power_supply_propval val;
	const char *saved = "362 -6137 44071\n";
	const char *bad[] = { "", "1\n", "1 0 44071", "-1 0 44071\n", "1 -8 44071 \n",
		"1 0 44071 0\n", "1\n0 44071\n", "1 1 44071\n", "1 -44071 44071\n",
		"2147483648 0 44071\n", "1 -2147483648 44071\n", "1 0 -2147483648\n",
		"1 0 26999\n", "1 0 50001\n", "1  0 44071\n", "x 0 44071\n" };

#define load_record(s) gm30_restore_store(&dev, NULL, s, strlen(s))
#define check(v) do { \
	val.intval = -1234; \
	assert(read_cycles(bm, &val) == ((v) < 0 ? -ENODATA : 0)); \
	assert(!g.ops_lock && val.intval == ((v) < 0 ? -1234 : (v))); \
} while (0)
	gm->bm = bm;
	gm->gauge = &g;
	gm->is_probe_done = gm->algo.active = true;
	gm->fg_cust_data.car_tune_value = 1000;
	bm->bs_data.psy = &psy;
	check(-1);
	for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++)
		assert(load_record(bad[i]) < 0);
	assert(gm30_restore_store(&dev, NULL, "1 0 44071\0\n", 11) < 0);
	assert(!samples && !changes);
	ncar = -7807;
	error = -EAGAIN;
	assert(load_record(saved) == -EAGAIN && !g.j10_history.threshold);
	error = 0;
	for (int i = 0; i < 2; i++) {
		ncar = i ? -44071 : -6136;
		assert(load_record(saved) == -ENODATA && g.j10_history.invalid);
		ncar = -7807;
		assert(load_record(saved) == -EALREADY && !changes);
		check(-1);
		g.j10_history = (struct j10_history){};
	}
	assert(load_record(saved) == (ssize_t)strlen(saved));
	assert(load_record(saved) == -EALREADY && changes == 1);
	check(362);
	ncar = -8480;
	check(362);
	error = -EAGAIN;
	check(-1);
	error = 0;
	ncar = -44070;
	check(362);
	ncar = -44071;
	check(363);
	check(363);
	ncar = -88142;
	check(364);
	ncar = -88141;
	check(-1);
	ncar = -89000;
	check(-1);
	assert(load_record(saved) == -EALREADY);
	puts("PASS one import, NCAR continuity, no duplicate discharge, rollover, retry and reset");
	for (int i = 0; i < 9; i++) {
		g.j10_history = (struct j10_history){};
		ncar = 0;
		assert(load_record("0 0 44071\n") > 0);
		check(0);
		switch (i) {
		case 0: gm->disableGM30 = true; break;
		case 1: gm->bat_plug_out = true; break;
		case 2: g.hw_status.is_bat_plugout = true; break;
		case 3: g.hw_status.rtc_invalid = true; break;
		case 4: g.hw_status.r_fg_value++; break;
		case 5: gm->fg_cust_data.car_tune_value++; break;
		case 6: gm->algo.active = false; break;
		case 7: g.hw_status.gspare3_reg = 0xe5; break;
		case 8: g.hw_status.gspare3_reg = 0; break;
		}
		check(-1);
		gm->disableGM30 = gm->bat_plug_out = false;
		g.hw_status.rtc_invalid = g.hw_status.is_bat_plugout = false;
		gm->algo.active = true;
		g.hw_status.gspare3_reg = 0x9b;
		g.hw_status.r_fg_value = DEFAULT_R_FG;
		gm->fg_cust_data.car_tune_value = 1000;
	}
	g.j10_history = (struct j10_history){};
	assert(load_record("512 0 27000\n") > 0);
	check(512);
	g.j10_history = (struct j10_history){};
	assert(load_record("2147483647 0 50000\n") > 0);
	check(INT_MAX);
	ncar = -50000;
	check(-1);
	gm->gauge = NULL;
	gm->bm = NULL;
	bm->bs_data.psy = NULL;
	puts("PASS zero, genuine 512, unplug, RTC, calibration, inactive gauge and overflow");
#undef load_record
#undef check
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

	replay(&bm);

	/* Preserve the existing weighted (bat_cycle + 1) for other boards. */
	board = "xiaomi,cannon";
	assert(!read_cycles(&bm, &val) && val.intval == 400);
	second.bat_plug_out = true;
	assert(!read_cycles(&bm, &val) && val.intval == 363);
	bm.gm1 = NULL;
	second.bat_plug_out = false;
	assert(!read_cycles(&bm, &val) && val.intval == 513);
	puts("PASS unseeded J10 returns ENODATA without reading Qmax or changing the result");
	puts("PASS non-J10 weighted, unplugged and second-only gauges");
	return 0;
}
