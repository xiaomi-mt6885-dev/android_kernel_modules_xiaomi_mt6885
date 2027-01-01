// SPDX-License-Identifier: GPL-2.0-only
/* Replay the staged MIUI sample function with a fake ADC and two supplies. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum power_supply_property {
	POWER_SUPPLY_PROP_ONLINE, POWER_SUPPLY_PROP_USB_TYPE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_CURRENT_NOW,
};
enum {
	POWER_SUPPLY_USB_TYPE_UNKNOWN, POWER_SUPPLY_USB_TYPE_SDP,
	POWER_SUPPLY_USB_TYPE_CDP, POWER_SUPPLY_USB_TYPE_DCP, POWER_SUPPLY_USB_TYPE_PD,
};
struct power_supply { int value[4]; };
struct work_struct {};
static struct power_supply pmu, port;
static int fast = -1, kind, online, adc, fail, events, delayed, drop;
static bool stopping;
static const char *last_event;
#define WRITE_ONCE(x, v) ((x) = (v))
#define READ_ONCE(x) (x)
#define power_supply_get_by_name(n) (!strcmp(n, "mt6360-chg.1.auto") ? &pmu : \
	(!strcmp(n, "tcpm-source-psy-5-004e") ? &port : NULL))
#define power_supply_put(p) ((void)0)
#define power_supply_changed(p) (++events)
#define kobject_uevent_env(k, a, env) (last_event = (env)[0], 0)
#define queue_delayed_work(q, w, d) (++delayed)
#define pr_info(...) ((void)ret)
#define iio_read_channel_processed(chan, v) sample_adc(v)

static int prop(struct power_supply *p, enum power_supply_property key)
{
	assert(p);
	return p->value[key];
}

static int sample_adc(int *v)
{
	if (drop == 1)
		pmu.value[0] = 0;
	if (drop == 2)
		port.value[0] = 0;
	if (drop == 3)
		port.value[3] = 0;
	*v = adc;
	return fail;
}
#include "sample.inc"

static void expect(int on, int quick, int type)
{
	delayed = 0;
	sample(NULL);
	assert(online == on && fast == quick && kind == type);
	assert(delayed == on);
	assert(!strcmp(last_event, quick ? "POWER_SUPPLY_QUICK_CHARGE_TYPE=1" :
		       "POWER_SUPPLY_QUICK_CHARGE_TYPE=0"));
}

int main(void)
{
	const int pd = POWER_SUPPLY_USB_TYPE_PD;
	int n;

	expect(0, 0, 0);
	pmu.value[0] = 1;
	pmu.value[1] = POWER_SUPPLY_USB_TYPE_SDP;
	expect(1, 0, POWER_SUPPLY_USB_TYPE_SDP);
	port = (struct power_supply){ {1, pd, 9000000, 1500000} };
	adc = 8820000;
	expect(1, 0, POWER_SUPPLY_USB_TYPE_SDP);
	pmu.value[1] = pd;
	expect(1, 1, pd);
	n = events;
	expect(1, 1, pd);
	assert(n == events);
	adc = 8249999;
	expect(1, 0, 0);
	adc = 9750001;
	expect(1, 0, 0);
	adc = 9000000;
	fail = -1;
	expect(1, 0, 0);
	fail = 0;
	port.value[2] = 5000000;
	expect(1, 0, pd);
	port.value[2] = 9000000;
	expect(1, 1, pd);
	drop = 2;
	expect(1, 0, 0);
	port.value[0] = 1;
	drop = 3;
	expect(1, 0, 0);
	port.value[3] = 1500000;
	drop = 1;
	expect(0, 0, 0);
	puts("PASS MIUI PD event, deduplication, host, ADC faults and detach during conversion");
	return 0;
}
