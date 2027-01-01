// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int64_t s64;
#define div_s64(n, d) ((s64)(n) / (d))
#define clamp_t(t, x, lo, hi) ({ t v = (x); v < lo ? lo : v > hi ? hi : v; })
#define bm_debug(gm, ...) do { if (0) printf(__VA_ARGS__); } while (0)
#include "state.inc"

struct fuel_gauge_custom_data {
	int aging_sel, diff_soc_setting, uisoc_update_type, discharge_tracking_time;
};
struct mtk_battery {
	struct mtk_battery_algo algo;
	struct fuel_gauge_custom_data fg_cust_data;
};
enum { GAUGE_PROP_COULOMB, BAT_PROP_UISOC_HT_INT_GAP, BAT_PROP_UISOC_LT_INT_GAP,
       BAT_PROP_COULOMB_INT_GAP };
static bool j10, online;
static int car;
static bool of_machine_is_compatible(const char *name)
{
	return j10 && !strcmp(name, "xiaomi,cezanne");
}
static int get_charger_exist(void) { return online; }
static int gauge_get_int_property(struct mtk_battery *gm, int prop)
{
	assert(prop == GAUGE_PROP_COULOMB);
	return car;
}
static void battery_set_property(struct mtk_battery *gm, int prop, int val)
{
	assert(val > 0);
}
static void set_fg_time(struct mtk_battery *gm, int sec) {}
/* Hold the OCV curve fixed at its initial temperature and DOD. */
static void Set_fg_c_d0_by_ocv(struct mtk_battery *gm, int ocv) {}
#include "algo.inc"

/* 074 at 37 C: 43965 is the unique Q satisfying all 100 logged
 * percentage[i] = mah[i] * 10000 / Q values (both charges in 0.1 mAh).
 */
static struct mtk_battery start(int ui, int soc, int quse)
{
	struct mtk_battery gm = {
		.algo = { .ui_soc = ui, .soc = soc, .fg_c_soc = soc,
			  .fg_c_d0_dod = 10000 - soc, .qmax_t_0ma_tb1 = quse,
			  .aging_factor = 10000 },
		.fg_cust_data.diff_soc_setting = DIFF_SOC_SETTING,
	};

	car = 0;
	online = true;
	fgr_update_uisoc_threshold(&gm);
	fgr_update_fg_bat_int1_threshold(&gm);
	return gm;
}

static int move_car(struct mtk_battery *gm, int to)
{
	car = to;
	/* FG_INTR_BAT_INT1_HT and FG_INTR_BAT_INT1_LT follow this order. */
	fgr_bat_int1_handler(gm);
	fgr_bat_int2_handler(gm, 0);
	return gm->algo.ui_soc;
}

static void replay(bool is_j10)
{
	j10 = is_j10;
	struct mtk_battery gm = start(1100, 1101, 43965);
	int gap = gm.algo.fg_bat_int1_gap;

	assert(gap == 219 && gm.algo.ht_gap == 439 && gm.algo.lt_gap == 220);
	int low = move_car(&gm, -gap);
	int back = move_car(&gm, 0);
	printf("%s at 37 C, 21.9 mAh out and back: 1100 -> %d -> %d (0.01%%)\n",
	       j10 ? "J10" : "Legacy", low, back);
	assert(low == (j10 ? 1050 : 1000));
	assert(back == (j10 ? 1100 : 1049));
}

int main(void)
{
	replay(false);
	replay(true);

	/* Vary Quse, direction and the position of IRQ boundaries. */
	for (int q = 35000; q <= 46000; q += 11) {
		struct mtk_battery gm = start(5000, 5000, q);
		int gap = gm.algo.fg_bat_int1_gap;

		for (int i = 1; i < 50; i++)
			move_car(&gm, -i * gap);
		for (int i = -50; i <= 50; i++) {
			int ui = move_car(&gm, i * gap);

			assert(abs((ui - 5000) * q - i * gap * 10000) <= q / 2);
		}
		for (int p = 50 * gap - (gap + 2); p > 0; p -= gap + 2)
			move_car(&gm, p);
		assert(move_car(&gm, 0) == 5000);
	}
	puts("PASS round trips across 1001 effective capacities");

	struct mtk_battery gm = start(5000, 5000, 43965);
	car = 219;
	fgr_bat_int2_l_handler(&gm);
	assert(gm.algo.ui_soc == 5000 && gm.algo.prev_car_bat0 == 0);
	fgr_bat_int2_h_handler(&gm);
	assert(gm.algo.ui_soc == 5050);
	assert(move_car(&gm, 219) == 5050);
	car = 0;
	fgr_bat_int2_l_handler(&gm);
	assert(gm.algo.ui_soc == 5000);
	assert(move_car(&gm, 800) == 5100);
	assert(move_car(&gm, 0) == 5000);
	gm = start(9990, 9990, 43965);
	assert(move_car(&gm, 219) == 10000);

	gm = start(0, 0, 43965);
	assert(gm.algo.ht_gap == 219 && gm.algo.lt_gap == 219);
	assert(move_car(&gm, -219) == 0);
	assert(move_car(&gm, 0) == 100);
	gm = start(50, 50, 43965);
	assert(move_car(&gm, -219) == 0);
	gm = start(100, 100, 43965);
	online = false;
	assert(move_car(&gm, -219) == 100);
	gm.algo.low_tracking_enable = 1;
	fgr_time_handler(&gm);
	assert(gm.algo.ui_soc == 0 && !gm.algo.low_tracking_enable);
	gm = start(200, 200, 43965);
	gm.algo.low_tracking_enable = 1;
	assert(move_car(&gm, -219) == 100);
	/* A charger holds the low tracking timer. */
	fgr_time_handler(&gm);
	assert(gm.algo.ui_soc == 100 && gm.algo.low_tracking_enable);
	gm = start(5000, 5000, 0);
	assert(move_car(&gm, 219) == 5000);
	assert(move_car(&gm, -219) == 5000);
	puts("PASS stale and duplicate IRQs, 1% step cap, full, low tracking, zero UI and zero Quse");
}
