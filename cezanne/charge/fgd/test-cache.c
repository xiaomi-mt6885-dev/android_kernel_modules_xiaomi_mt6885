// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the vendor cache itself, including a read before the first timeout. */
#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>

typedef long long ktime_t;
static ktime_t now;
#define ktime_get_boottime() now
#define ktime_sub(a, b) ((a) - (b))
#define ktime_to_ms(t) (t)
enum gauge_property { CIC2, IAVG, OTHER };
struct property_control {
	int val[2], diff_time_th[2], binder_counter;
	ktime_t last_prop_update_time[2];
};
struct mtk_battery {
	struct property_control prop_control;
	bool no_prop_timeout_control;
	int calls, result, data;
};
static int prop_control_mapping(enum gauge_property gp)
{
	return gp == OTHER ? -1 : (int)gp;
}
static int gauge_get_property(struct mtk_battery *gm, enum gauge_property gp, int *val)
{
	gm->calls++;
	if (!gm->result)
		*val = gm->data + (int)gp;
	return gm->result;
}
#include "cache.inc"

int main(void)
{
	for (int gp = CIC2; gp <= IAVG; gp++) {
		struct mtk_battery gm = { .data = -241 };
		struct property_control *pc = &gm.prop_control;
		int val = 975;
		now = 1;
		pc->diff_time_th[gp] = 500;
		gm.result = -EIO;
		assert(gauge_get_property_control(&gm, gp, &val, 1) == -EIO);
		assert(val == 975 && !pc->last_prop_update_time[gp] && !pc->val[gp]);
		gm.result = 0;
		assert(!gauge_get_property_control(&gm, gp, &val, 1) && val == -241 + gp);
		now = 501;
		gm.result = -ETIMEDOUT;
		assert(!gauge_get_property_control(&gm, gp, &val, 1) && gm.calls == 2);
		now++;
		val = 876;
		for (int i = 0; i < 3; i++) {
			gm.no_prop_timeout_control = i == 2;
			assert(gauge_get_property_control(&gm, gp, &val, i != 1) == -ETIMEDOUT);
			assert(val == 876 && pc->val[gp] == -241 + gp);
			assert(pc->last_prop_update_time[gp] == 1);
		}
		gm.no_prop_timeout_control = false;
		gm.data = 55;
		gm.result = 0;
		assert(!gauge_get_property_control(&gm, gp, &val, 1));
		assert(val == 55 + gp && pc->last_prop_update_time[gp] == now);
		assert(!gauge_get_property_control(&gm, OTHER, &val, 1) && val == 57);
		assert(pc->val[gp] == 55 + gp && gm.calls == 7);
	}
	puts("PASS CIC2/IAVG cold cache, expiry, failed refresh, retry and uncached properties");
}
