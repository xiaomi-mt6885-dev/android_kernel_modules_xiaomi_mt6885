// SPDX-License-Identifier: GPL-2.0-only
/* Host replay of MT6359P signed CAR and J10 GM30 cycle accounting. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int64_t s64;
typedef uint32_t u32;
#define BIT(bit) (1UL << (bit))
#define div_s64(a, b) ((s64)(a) / (b))
#define do_div(a, b) ((a) /= (b))
#define min_t(t, a, b) ((t)(a) < (t)(b) ? (t)(a) : (t)(b))
#define bm_debug(gm, ...) do { if (0) printf(__VA_ARGS__); } while (0)
#define bm_err bm_debug
enum { GAUGE_HW_V1000 = 1000, GAUGE_HW_V2000 = 2000 };
enum { GAUGE_PROP_COULOMB, GAUGE_PROP_HW_VERSION, GAUGE_PROP_HW_INFO,
       GAUGE_PROP_RESET, FG_INTR_BAT_CYCLE };

struct mtk_gauge_sysfs_field_info;
struct mtk_battery_sysfs_field_info;
struct mtk_gauge {
	struct mtk_battery *gm;
	struct { int r_fg_value; } hw_status;
	struct { int ncar; } fg_hw_info;
	void *regmap;
};
struct mtk_battery {
	struct mtk_gauge *gauge;
	struct { int car_tune_value; } fg_cust_data;
	struct { int car_diff; } log;
	bool ops_lock, j10_cycle_car_valid, disableGM30;
	int bat_cycle_car, bat_cycle_ncar, bat_cycle_thr;
	int sw_iavg_time, sw_iavg_car;
};
static bool j10 = true;
static bool of_machine_is_compatible(const char *name)
{
	assert(!strcmp(name, "xiaomi,cezanne"));
	return j10;
}
static void mutex_lock(bool *lock) { assert(!*lock); *lock = true; }
static void mutex_unlock(bool *lock) { assert(*lock); *lock = false; }
static int ktime_get_boottime(void) { return 15; }

static int regmap_update_bits(void *, unsigned int, unsigned int, unsigned int);
static int regmap_read(void *, unsigned int, unsigned int *);
#include "gauge.inc"

static struct {
	u32 raw;
	int io, fail, timeout, resets, hw_refresh, irq, version;
	int pre, clears, releases, polls, reads, fail_read, after_reset;
	bool latched;
} hw;

static int regmap_update_bits(void *map, unsigned int reg, unsigned int mask,
			      unsigned int value)
{
	assert(reg == PMIC_FG_SW_READ_PRE_ADDR && !(value & ~mask));
	if (mask == BIT(PMIC_FG_SW_READ_PRE_SHIFT)) {
		if (value)
			hw.pre++;
		else
			hw.releases++;
		hw.latched = !!value;
	} else {
		assert(mask == BIT(PMIC_FG_SW_CLEAR_SHIFT));
		if (!value)
			hw.clears++;
	}
	return ++hw.io == hw.fail ? -EIO : 0;
}

static int regmap_read(void *map, unsigned int reg, unsigned int *value)
{
	if (++hw.io == hw.fail)
		return -EIO;
	if (reg == PMIC_FG_LATCHDATA_ST_ADDR) {
		hw.polls++;
		*value = (hw.timeout == 2 || (hw.timeout != 1 && hw.latched)) ?
			BIT(PMIC_FG_LATCHDATA_ST_SHIFT) : 0;
	} else if (reg == PMIC_FG_CAR_15_00_ADDR) {
		*value = hw.raw & 0xffff;
	} else {
		assert(reg == PMIC_FG_CAR_31_16_ADDR);
		*value = hw.raw >> 16;
	}
	return 0;
}

static void set_car(int car)
{
	u32 bits = ((s64)abs(car) * 100000 + UNIT_CHARGE / 2) / UNIT_CHARGE;

	hw.raw = car < 0 ? ~bits : bits;
}

static int gauge_get_property(struct mtk_battery *gm, int prop, int *val)
{
	assert(prop == GAUGE_PROP_COULOMB && gm->ops_lock == j10);
	if (++hw.reads == hw.fail_read) {
		*val = 0;
		return -EIO;
	}
	return coulomb_get(gm->gauge, NULL, val);
}

static int gauge_get_int_property(struct mtk_battery *gm, int prop)
{
	int out = 0;

	assert(!j10);
	if (prop == GAUGE_PROP_HW_VERSION)
		return hw.version;
	gauge_get_property(gm, prop, &out);
	return out;
}

static int gauge_set_property(struct mtk_battery *gm, int prop, int val)
{
	assert(gm->ops_lock == j10);
	if (prop == GAUGE_PROP_RESET) {
		set_car(hw.after_reset);
		hw.resets++;
	} else {
		assert(prop == GAUGE_PROP_HW_INFO);
		hw.hw_refresh++;
	}
	return 0;
}

static void gauge_coulomb_before_reset(struct mtk_battery *gm)
{
	assert(gm->ops_lock == j10);
}
static void gauge_coulomb_after_reset(struct mtk_battery *gm)
{
	assert(gm->ops_lock == j10);
}
static void wakeup_fg_algo(struct mtk_battery *gm, int reason)
{
	assert(reason == FG_INTR_BAT_CYCLE);
	hw.irq++;
}

#include "cycle.inc"
static void boot(struct mtk_battery *gm)
{
	int hw_version = hw.version;

#include "boot.inc"
}

static struct mtk_battery gm;
static struct mtk_gauge gauge;
static void setup(int car)
{
	memset(&hw, 0, sizeof(hw));
	hw.version = GAUGE_HW_V2000;
	gm = (struct mtk_battery){ .gauge = &gauge, .fg_cust_data = { 1000 } };
	gauge = (struct mtk_gauge){ .gm = &gm, .hw_status = { DEFAULT_R_FG } };
	set_car(car);
}

static void sample(int car, int total)
{
	set_car(car);
	fg_sw_bat_cycle_accu(&gm);
	assert(!gm.ops_lock && gm.bat_cycle_car == car && gm.bat_cycle_ncar == total);
}

static void test_car_decode(void)
{
	int v = 72;

	assert(j10_decode_car(BIT(31), 50, 1000, &v) == -ERANGE && v == 72);
	assert(j10_decode_car(1, 0, 1000, &v) == -EINVAL && v == 72);
	assert(j10_decode_car(1, 50, -1, &v) == -EINVAL && v == 72);
	assert(j10_decode_car(INT_MAX, 1, INT_MAX, &v) == -ERANGE && v == 72);
	for (u32 i = 0; i < 100000; i++) {
		u32 magnitude = (i * UINT32_C(1717986919)) & INT_MAX;
		int r = 20 + i % 85, t = 900 + i % 201;
		s64 charge = (s64)magnitude * UNIT_CHARGE / 1000;

		charge = (charge / 10 + 5) / 10;
		charge = charge * DEFAULT_R_FG / r;
		charge = charge * t / 1000;
		assert(!j10_decode_car(magnitude, r, t, &v) && v == charge);
		assert(!j10_decode_car(~magnitude, r, t, &v) && v == -charge);
	}
	puts("PASS signed CAR decode, rounding, calibration and bounds");
}

static void test_io(void)
{
	for (int i = 1; i <= 10; i++) {
		int out = 777;

		setup(-1212);
		if (i <= 8)
			hw.fail = i;
		else
			hw.timeout = i - 8;
		assert(coulomb_get(&gauge, NULL, &out) == (i <= 8 ? -EIO : -ETIMEDOUT));
		assert(out == 777 && hw.pre == 1 && hw.releases == 1 && hw.clears == 1);
		assert(!hw.latched && (i <= 8 || hw.polls == 1001));
		hw.io = 0;
		boot(&gm);
		assert(!gm.j10_cycle_car_valid && !gm.bat_cycle_ncar && !gm.ops_lock);
		hw.timeout = hw.fail = 0;
		sample(-1212, 0);
	}
	puts("PASS eight regmap faults, two latch timeouts and recovery");
}

static void test_warm_boot(void)
{
	setup(-1212);
	boot(&gm);
	assert(gm.j10_cycle_car_valid && gm.bat_cycle_car == -1212);
	assert(!gm.bat_cycle_ncar && !gm.ops_lock && !hw.hw_refresh);
	reset_set(&gm, NULL, 0);
	assert(!gm.bat_cycle_ncar && gm.j10_cycle_car_valid && !gm.bat_cycle_car);
	assert(gm.log.car_diff == -1212 && hw.resets == 1 && !gm.ops_lock);
	sample(-221, 221);
	sample(-441, 441);
	sample(-662, 662);
	sample(-500, 662);
	sample(200, 662);
	sample(200, 662);
	sample(-30, 892);
	hw.fail_read = hw.reads + 1;
	set_car(-125);
	fg_sw_bat_cycle_accu(&gm);
	assert(gm.bat_cycle_car == -30 && gm.bat_cycle_ncar == 892 && !gm.ops_lock);
	sample(-130, 992);
	gm.bat_cycle_ncar = INT_MAX - 10;
	sample(-141, INT_MAX);
	puts("PASS 086a warm boot, signed discharge, charging, read gaps and saturation");
}

static void test_reset(void)
{
	for (int fail = 1; fail <= 3; fail++) {
		setup(320);
		boot(&gm);
		hw.after_reset = -3;
		hw.fail_read = hw.reads + fail;
		reset_set(&gm, NULL, 0);
		assert(!gm.ops_lock && !gm.bat_cycle_ncar);
		assert(gm.log.car_diff == (fail == 2 ? 0 : 320));
		assert(gm.j10_cycle_car_valid == (fail != 3));
		if (fail == 3)
			sample(-10, 0);
		else
			sample(-10, 7);
	}
	setup(0);
	boot(&gm);
	sample(-15, 15);
	gm.disableGM30 = true;
	reset_set(&gm, NULL, 0);
	assert(!hw.resets && gm.bat_cycle_car == -15);
	puts("PASS verified post-reset origin, failed reads, valid zero and disabled gauge");
}

static void test_legacy(void)
{
	j10 = false;
	setup(-1212);
	boot(&gm);
	assert(!hw.reads);
	sample(-1212, 1212);
	sample(-1211, 1212);
	reset_set(&gm, NULL, 0);
	assert(!gm.j10_cycle_car_valid && !gm.bat_cycle_car);
	hw.version = GAUGE_HW_V1000;
	gm.bat_cycle_thr = 1250;
	sample(-38, 0);
	assert(hw.irq == 1);
	puts("PASS other boards retain existing V2000 and V1000 behavior");
}

int main(void)
{
	test_car_decode();
	test_io();
	test_warm_boot();
	test_reset();
	test_legacy();
	return 0;
}
