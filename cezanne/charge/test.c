// SPDX-License-Identifier: GPL-2.0-only
/* Host-side fault injection for the MT6360 policy. No device interaction. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef long long s64;
#define div_s64(x, y) ((x) / (y))
#define min_t(t, x, y) min((t)(x), (t)(y))
#define IS_ERR_OR_NULL(p) (!(p))
typedef unsigned char u8;
typedef unsigned int u32;
#define BIT(n) (1U << (n))
#define GENMASK(h, l) ((BIT((h) + 1) - 1) & ~(BIT(l) - 1))
#define ARRAY_SIZE(x) (sizeof(x) / sizeof(*(x)))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define rounddown(a, b) ((a) / (b) * (b))
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
#define fallthrough __attribute__((fallthrough))
#define HZ 1000
#define msecs_to_jiffies(x) (x)
#define time_before(a, b) ((long)((a) - (b)) < 0)
#define usleep_range(a, b) ((void)0)
#define dev_warn_ratelimited(...) ((void)0)
#define dev_err_probe(d, r, ...) (r)
#define POWER_SUPPLY_HEALTH_GOOD 1
#define PHY_MODE_USB_DEVICE 1
#define phy_set_mode_ext(p, m, v) 0
#define cancel_delayed_work(w) ((void)0)
#define cancel_delayed_work_sync(w) (delay_ms = -1)
#define mod_delayed_work(q, w, d) (delay_ms = (d))
#define power_supply_get_drvdata(p) ((p)->mci)
#define power_supply_changed(p) (++events)
#define power_supply_get_by_name(n) (!strcmp(n, "tcpm-source-psy-5-004e") ? \
	(pd_present ? &tcpm : NULL) : (battery ? &psy : NULL))
#define power_supply_put(p) ((void)0)
#define dev_get_drvdata(d) ((d)->mci)
#define of_find_node_by_path(n) (!strcmp((n), "/i2c9@11CB1000/xmusb350-charger@35") ? &node : NULL)
#define of_device_is_available(n) true
#define of_device_is_compatible(n, c) (!strcmp(c, "xm,xmusb350-charger"))
#define of_find_i2c_device_by_node(n) (&client_fake)
#define of_node_put(n) ((void)0)
#define device_trylock(d) true
#define device_unlock(d) ((void)0)
#define device_is_registered(d) true
#define put_device(d) ((void)0)
#define i2c_check_functionality(a, f) true

enum power_supply_property {
	POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_HEALTH, POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_ONLINE, POWER_SUPPLY_PROP_STATUS, POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT, POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE, POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT,
	POWER_SUPPLY_PROP_PRECHARGE_CURRENT, POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT,
	POWER_SUPPLY_PROP_USB_TYPE, POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_CURRENT_NOW, POWER_SUPPLY_PROP_VOLTAGE_NOW,
};
enum {
	POWER_SUPPLY_USB_TYPE_UNKNOWN, POWER_SUPPLY_USB_TYPE_SDP,
	POWER_SUPPLY_USB_TYPE_DCP, POWER_SUPPLY_USB_TYPE_CDP,
	POWER_SUPPLY_USB_TYPE_C, POWER_SUPPLY_USB_TYPE_PD, POWER_SUPPLY_USB_TYPE_PD_PPS,
	POWER_SUPPLY_STATUS_UNKNOWN, POWER_SUPPLY_STATUS_DISCHARGING, POWER_SUPPLY_STATUS_NOT_CHARGING,
	POWER_SUPPLY_STATUS_CHARGING, POWER_SUPPLY_STATUS_FULL, POWER_SUPPLY_CHARGE_TYPE_FAST,
	POWER_SUPPLY_CHARGE_TYPE_TRICKLE, POWER_SUPPLY_CHARGE_TYPE_NONE,
};

struct mutex { bool locked; };
struct delayed_work {};
struct notifier_block {};
struct power_supply_desc {};
struct device_node {};
struct iio_channel { int id; };
struct regmap {};
struct power_supply { struct mt6360_chg_info *mci; };
struct mtk_battery { bool is_probe_done, disableGM30, bat_plug_out; };
struct mtk_battery_manager {
	struct { struct power_supply *chg_psy; } bs_data;
	struct mtk_battery *gm1;
};
struct device { void *driver; struct device_node *of_node; struct mt6360_chg_info *mci; };
struct i2c_adapter { int nr; };
struct i2c_client { struct device dev; struct i2c_adapter *adapter; int addr; };
union power_supply_propval { int intval; };
struct linear_range { unsigned int lo, hi, step; };
#define REGULATOR_LINEAR_RANGE(v, n, m, step) {v, m, step}

static struct device_node node;
static struct i2c_adapter adapter = {9};
static struct i2c_client client_fake = { { NULL, &node }, &adapter, 0x35 };
static struct power_supply psy, tcpm;
static bool pd_present, lose_pd;
static int pd_kind, pd_uv, pd_on, pd_ua, bat_uv, jc_raw;
static struct iio_channel junction;
static struct device dev;
static struct iio_channel adc, ibus;
static bool change_aicr;
static unsigned long jiffies;
static int delay_ms, events, xm_status, temp, present, health, uv, supply_err, adc_err;
static int read_err, write_err, writes, xm_reads;
static bool battery, unplug_adc;
static unsigned int regs[1024];

static void mutex_lock(struct mutex *lock)
{
	assert(!lock->locked);
	lock->locked = true;
}
static void mutex_unlock(struct mutex *lock)
{
	assert(lock->locked);
	lock->locked = false;
}
static int linear_range_get_value(const struct linear_range *r, u32 sel, u32 *v)
{
	if (sel > r->hi)
		return -EINVAL;
	*v = r->lo + sel * r->step;
	return 0;
}
static void linear_range_get_selector_within(const struct linear_range *r, u32 x, u32 *sel)
{
	*sel = x < r->lo ? 0 : min(r->hi, (x - r->lo) / r->step);
}
static int regmap_read(struct regmap *map, int reg, unsigned int *v)
{
	assert(reg > 0 && reg < ARRAY_SIZE(regs));
	if (read_err == reg)
		return -EIO;
	*v = regs[reg];
	return 0;
}
static int regmap_update_bits(struct regmap *map, int reg, u32 mask, u32 val)
{
	assert(reg > 0 && reg < ARRAY_SIZE(regs));
	if (write_err == reg)
		return -EIO;
	writes++;
	regs[reg] = (regs[reg] & ~mask) | (val & mask);
	return 0;
}
static int i2c_smbus_read_word_data(struct i2c_client *c, int reg)
{
	assert(c == &client_fake && reg == 0x11 && !c->dev.driver);
	xm_reads++;
	return xm_status;
}
static int mt6360_charger_get_property(struct power_supply *psy,
				       enum power_supply_property prop, union power_supply_propval *v);
static int power_supply_get_property(struct power_supply *bat, int prop,
				     union power_supply_propval *v)
{
	if (prop == supply_err)
		return -EIO;
	if (bat == &tcpm) {
		switch (prop) {
		case POWER_SUPPLY_PROP_ONLINE: v->intval = pd_on; break;
		case POWER_SUPPLY_PROP_VOLTAGE_NOW: v->intval = pd_uv; break;
		case POWER_SUPPLY_PROP_CURRENT_NOW: v->intval = pd_ua; break;
		case POWER_SUPPLY_PROP_USB_TYPE: v->intval = pd_kind; break;
		default: assert(0);
		}
		return 0;
	}
	switch (prop) {
	case POWER_SUPPLY_PROP_VOLTAGE_NOW: v->intval = bat_uv; break;
	case POWER_SUPPLY_PROP_STATUS: return mt6360_charger_get_property(bat, prop, v);
	case POWER_SUPPLY_PROP_TEMP: v->intval = temp; break;
	case POWER_SUPPLY_PROP_PRESENT: v->intval = present; break;
	case POWER_SUPPLY_PROP_HEALTH: v->intval = health; break;
	default: assert(0);
	}
	return 0;
}
static int iio_read_channel_processed(struct iio_channel *ch, int *v)
{
	assert(ch == &adc || ch == &ibus);
	*v = ch == &ibus ? 420000 : uv;
	if (change_aicr)
		regs[0x313] = 0;
	if (unplug_adc)
		regs[0x3e7] = 0;
	if (lose_pd)
		pd_on = 0;
	return adc_err;
}

static int iio_read_channel_raw(struct iio_channel *ch, int *v)
{
	assert(ch == &junction);
	*v = jc_raw;
	return jc_raw < 0 ? -EIO : 0;
}

#include "driver.inc"

static struct mt6360_chg_info state;

static int get(enum power_supply_property prop)
{
	union power_supply_propval v;
	assert(!mt6360_charger_get_property(&psy, prop, &v));
	return v.intval;
}

static int set(enum power_supply_property prop, int value)
{
	union power_supply_propval v = { value };
	return mt6360_charger_set_property(&psy, prop, &v);
}

static void setup(int start, bool j10)
{
	state = (struct mt6360_chg_info){ .j10 = j10, .vbus = &adc, .ibus = &ibus, .psy = &psy,
					  .dev = &dev, .vinovp = 6500000 };
	psy.mci = dev.mci = &state;
	memset(regs, 0, sizeof(regs));
	regs[0x312] = BIT(0); /* CHG_EN */
	regs[0x313] = ((start - 100000) / 50000) << 2;
	regs[0x314] = 55 << 1; /* 4.45 V */
	regs[0x317] = 4 << 2; /* 500 mA */
	regs[0x34a] = 1 << 6;
	regs[0x327] = 4 << 4;
	regs[0x3e7] = BIT(4);
	jiffies = ULONG_MAX - 3400;
	adc_err = events = read_err = write_err = writes = xm_reads = unplug_adc = 0;
	supply_err = -1;
	pd_present = lose_pd = false;
	present = health = battery = 1;
	client_fake.dev.driver = NULL;
	xm_status = 5;
	temp = 250;
	uv = 5000000;
	assert(!mt6360_chg_init_setting(&state));
	assert((regs[0x361] & 0x60) == 0x20);
	assert(!regs[0x322]);
}

static int tick(bool poll, int elapsed_ms)
{
	delay_ms = -1;
	jiffies += elapsed_ms;
	mt6360_detect(&state, poll);
	assert(!state.chgdet_lock.locked);
	return get(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT);
}

static void to_ac(void)
{
	setup(1500000, true);
	assert(tick(false, 0) == 500000 && events == 1 && delay_ms == 350);
	assert(tick(true, 350) == 500000);
	assert(tick(true, 1999) == 500000);
	assert(tick(true, 1) == 1000000);
	assert(tick(true, 2000) == 1500000);
	assert(get(POWER_SUPPLY_PROP_CURRENT_MAX) == 1500000);
	assert(get(POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT) == 500000);
	assert(get(POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE) == 4450000);
}

static void check_types(void)
{
	int usb, xm, i;
	for (usb = 0; usb < 8; usb++) {
		for (xm = -1; xm <= 0xffff; xm++) {
			int ac = (usb == 4 && xm == 5) || (usb == 5 && xm == 4);
			setup(500000, true);
			regs[0x327] = usb << 4;
			xm_status = xm;
			assert(tick(false, 0) == 500000 && !xm_reads);
			for (i = 0; i < 4; i++) {
				int ua = tick(true, 2000);
				assert(ua == (ac ? min(1500000, 500000 * (i + 1)) : 500000));
			}
			if (usb == 2 || usb == 3 || xm == 3)
				assert(state.psy_usb_type == POWER_SUPPLY_USB_TYPE_SDP);
		}
	}
	puts("PASS 8 PMU types x 65,537 XMUSB350 values, including error bytes, read failure and disagreement");
}

static void check_faults(void)
{
	static const int bad_reads[] = { 0x3e7, 0x327, 0x3e0, 0x311, 0x312, 0x34a, 0x314, 0x317 };
	int i;

	for (i = 0; i < ARRAY_SIZE(bad_reads); ++i) {
		to_ac();
		read_err = bad_reads[i];
		assert(tick(true, 2000) == 500000);
	}

#define DROP_ON(condition) do { to_ac(); condition; assert(tick(true, 2000) == 500000); } while (0)
	DROP_ON(temp = 149);
	DROP_ON(temp = 420);
	DROP_ON(present = 0);
	DROP_ON(health = 2);
	DROP_ON(battery = false);
	DROP_ON(supply_err = POWER_SUPPLY_PROP_TEMP);
	DROP_ON(supply_err = POWER_SUPPLY_PROP_HEALTH);
	DROP_ON(supply_err = POWER_SUPPLY_PROP_PRESENT);
	DROP_ON(regs[0x311] = BIT(3));
	DROP_ON(regs[0x311] = BIT(0));
	DROP_ON(regs[0x312] &= ~BIT(0));
	DROP_ON(regs[0x3e0] = BIT(4));
	DROP_ON(regs[0x3e0] = BIT(6));
	DROP_ON(regs[0x34a] = 3 << 6);
	DROP_ON(regs[0x34a] = 2 << 6);
	DROP_ON(regs[0x317] = 20 << 2);
	assert(get(POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT) == 2100000);
	DROP_ON(regs[0x314] = 56 << 1);
	DROP_ON(client_fake.dev.driver = &dev);
	DROP_ON(xm_status = -EIO);
	DROP_ON(xm_status = 0x105);
	DROP_ON(xm_status = 3);
	DROP_ON(state.vbus = NULL);
	DROP_ON(adc_err = -ETIMEDOUT);
	DROP_ON(unplug_adc = true);
	DROP_ON(uv = 5250001);
	DROP_ON(uv = 4749999);
	uv = 5000000;
	assert(tick(true, 29999) == 500000);
	assert(tick(true, 1) == 500000);
	assert(tick(true, 2000) == 1000000);
	assert(tick(true, 2000) == 1500000);
	temp = 150;
	uv = 4750000;
	assert(tick(true, 2000) == 1500000);
	temp = 419;
	uv = 5250000;
	assert(tick(true, 2000) == 1500000);
	regs[0x3e7] = 0;
	assert(tick(false, 1) == 500000 && delay_ms < 0 && !regs[0x322]);
	assert(get(POWER_SUPPLY_PROP_CURRENT_MAX) == 0);
	assert(get(POWER_SUPPLY_PROP_USB_TYPE) == POWER_SUPPLY_USB_TYPE_UNKNOWN);

	to_ac();
	write_err = 0x313;
	regs[0x3e7] = 0;
	assert(tick(false, 0) == 1500000 && delay_ms == 350);
	write_err = 0;
	assert(tick(true, 350) == 500000 && delay_ms < 0);

	setup(500000, true);
	write_err = 0x322;
	assert(tick(false, 0) == 500000 && state.pwr_rdy && !state.bc12_en);
	assert(events == 1 && delay_ms == 350);
	write_err = 0;
	assert(tick(true, 350) == 500000 && state.bc12_en && regs[0x322]);
	regs[0x327] = 1 << 4;
	for (i = 0; i < 6; ++i)
		assert(tick(true, 350) == 500000);
	assert(delay_ms == 2000);
	puts("PASS temperature, VBUS, MIVR/TREG, offline, suspend input, OTG, fault injection, recovery and cooldown");
}

static void check_ichg(void)
{
	const enum power_supply_property ichg = POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT;
	const enum power_supply_property max_ichg =
		POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX;
	int before;

	to_ac();
	before = writes;
	assert(set(ichg, 2000001) == -ERANGE);
	assert(set(ichg, INT_MAX) == -ERANGE);
	assert(writes == before && get(ichg) == 500000);
	assert(get(max_ichg) == 2000000);
	assert(!set(ichg, 2000000) && get(ichg) == 2000000);
	assert(tick(true, 2000) == 1500000);
	assert(!set(ichg, 0) && get(ichg) == 100000);
	assert(!set(ichg, 99999) && get(ichg) == 100000);

	/* Reconnecting DCP may raise AICR but must preserve a lower ICHG. */
	assert(!set(ichg, 300000));
	regs[0x3e7] = 0;
	assert(tick(false, 1) == 500000);
	regs[0x3e7] = BIT(4);
	assert(tick(false, 1) == 500000);
	assert(tick(true, 350) == 500000);
	assert(tick(true, 2000) == 1000000);
	assert(tick(true, 2000) == 1500000);
	assert(get(ichg) == 300000);

	setup(500000, false);
	assert(get(max_ichg) == 5000000);
	assert(!set(ichg, 5000000) && get(ichg) == 5000000);
	puts("PASS J10 ICHG ceiling, rejected writes, minimum, DCP reconnect and generic ICHG");
}

static void check_limits(void)
{
	int before, prop, ua;
	to_ac();
	before = writes;
	for (prop = POWER_SUPPLY_PROP_ONLINE; prop <= POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT; prop++)
		assert(set(prop, -1) == -EINVAL);
	assert(set(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, 0) == -ERANGE);
	assert(set(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, 99999) == -ERANGE);
	assert(set(POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE, 4460000) == -ERANGE);
	assert(writes == before);
	assert(!set(POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT, 4400000));
	assert(get(POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT) == 4400000);
	assert(get(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT) == 1500000);
	assert(!set(POWER_SUPPLY_PROP_ONLINE, 0));
	assert(get(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT) == 500000);
	assert(tick(true, 2000) == 500000);

	for (ua = 100000; ua <= 1550000; ua += 12500) {
		int cap = min(ua, 1500000) / 50000 * 50000;
		to_ac();
		assert(!set(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, ua));
		assert(get(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT) == cap);
		assert(tick(true, 2000) == cap);
		assert(tick(false, 0) == min(cap, 500000));
		assert(tick(true, 2000) == min(cap, 500000));
	}

	setup(250000, true);
	assert(tick(false, 0) == 250000);
	for (ua = 0; ua < 4; ua++)
		assert(tick(true, 2000) == 250000);

	to_ac();
	regs[0x313] = 4 << 2;
	assert(tick(true, 2000) == 300000);
	assert(tick(true, 2000) == 300000);

	to_ac();
	assert(!mt6360_charger_suspend(&dev));
	assert(state.suspended && delay_ms < 0);
	assert(tick(false, 1) == 500000 && delay_ms < 0);
	assert(!mt6360_charger_resume(&dev) && !state.suspended && delay_ms == 0);
	assert(tick(true, 1) == 500000);
	assert(tick(true, 2000) == 1000000);

	setup(800000, false);
	assert(tick(false, 0) == 800000 && events == 1);
	assert(tick(true, 350) == 800000 && delay_ms < 0);
	assert(!xm_reads && get(POWER_SUPPLY_PROP_USB_TYPE) == POWER_SUPPLY_USB_TYPE_DCP);
	puts("PASS signed writes, CV/MIVR, 117 user caps, inherited limits, PM and non-J10 control");
}

static void check_battery_status(void)
{
	struct mtk_battery gm = { .is_probe_done = true };
	struct mtk_battery_manager bm = { .bs_data.chg_psy = &psy, .gm1 = &gm };
	union power_supply_propval val;
	int before;

	setup(500000, true);
	regs[0x327] = 2 << 4;
	xm_status = 3;
	tick(false, 0);
	tick(true, 350);
	before = events;
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_CHARGING);
	assert(j10_seconds_to_full(9, 45000, -10) == 0);
	assert(j10_seconds_to_full(9, 45000, 0) == 0);
	assert(j10_seconds_to_full(9, 45000, 5000) == 29484);
	assert(j10_seconds_to_full(100, 45000, 5000) == 0);
	assert(j10_seconds_to_full(0, INT_MAX, 1) == INT_MAX);
	assert(tick(true, 2000) == 500000 && events == before);
	regs[0x34a] = 2 << 6;
	assert(tick(true, 2000) == 500000 && events == before + 1);
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_FULL);
	assert(tick(true, 2000) == 500000 && events == before + 1);
	regs[0x34a] = 3 << 6;
	assert(tick(true, 2000) == 500000 && events == before + 2);
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_NOT_CHARGING);
	regs[0x34a] = 0;
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_NOT_CHARGING);
	regs[0x34a] = 1 << 6;
	regs[0x311] = BIT(3);
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_NOT_CHARGING);
	regs[0x311] = BIT(0);
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_NOT_CHARGING);
	regs[0x311] = 0;
	regs[0x312] &= ~BIT(0);
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_NOT_CHARGING);
	regs[0x312] |= BIT(0);
	assert(tick(true, 2000) == 500000 && events == before + 3);
	gm.bat_plug_out = true;
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_NOT_CHARGING);
	gm.bat_plug_out = false;
	gm.is_probe_done = false;
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_UNKNOWN);
	gm.is_probe_done = true;
	read_err = 0x312;
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_UNKNOWN);
	read_err = 0;
	regs[0x3e7] = 0;
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_DISCHARGING);
	bm.bs_data.chg_psy = NULL;
	assert(j10_battery_status(&bm) == POWER_SUPPLY_STATUS_UNKNOWN);

	setup(500000, false);
	regs[0x34a] = 3 << 6;
	assert(mt6360_charger_get_status(&state, &val) == -EIO);
	puts("PASS J10 status, full, charge fault, OTG, disabled, detach, notifications and time to full");
}

static void check_input_adc(void)
{
	union power_supply_propval v;
	int before;
	const int amps = POWER_SUPPLY_PROP_CURRENT_NOW;
	const int volts = POWER_SUPPLY_PROP_VOLTAGE_NOW;

	setup(500000, true);
	regs[0x327] = 2 << 4;
	xm_status = 3;
	tick(false, 0);
	tick(true, 350);
	before = writes;
	uv = 4762500;
	assert(get(volts) == uv && get(amps) == 420000);
	assert(get(POWER_SUPPLY_PROP_CURRENT_MAX) == 500000 && before == writes);
	adc_err = -ETIMEDOUT;
	assert(mt6360_charger_get_property(&psy, volts, &v) == -ENODATA);
	adc_err = 0;
	state.ibus = NULL;
	assert(mt6360_charger_get_property(&psy, amps, &v) == -ENODATA);
	assert(get(volts) == uv);
	state.ibus = &ibus;
	assert(!set(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, 100000));
	assert(!set(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, 1500000));
	assert(delay_ms == 0 && get(POWER_SUPPLY_PROP_CURRENT_MAX) == 100000);
	assert(tick(true, 0) == 500000);
	assert(tick(true, 2000) == 500000);
	change_aicr = true;
	assert(mt6360_charger_get_property(&psy, amps, &v) == -ENODATA);
	change_aicr = false;
	unplug_adc = true;
	assert(mt6360_charger_get_property(&psy, volts, &v) == -ENODATA);
	assert(get(volts) == 0 && get(amps) == 0);
	assert(!mt6360_charger_suspend(&dev));
	assert(mt6360_charger_get_property(&psy, amps, &v) == -ENODATA);
	setup(500000, false);
	assert(mt6360_charger_get_property(&psy, volts, &v) == -ENODATA);
	puts("PASS J10 live input ADC, attach changes, scaling race, SDP recheck and suspend");
}

static void setup_pd(void)
{
	setup(500000, true);
	state.fixed_pd = true;
	state.vinovp = 11000000;
	state.junction = &junction;
	assert(!mt6360_chg_init_setting(&state));
	assert((regs[0x361] & 0x60) == 0x40);
	assert(j10_pd_ovp(&state));
	pd_present = 1;
	pd_kind = POWER_SUPPLY_USB_TYPE_PD;
	pd_on = 1;
	pd_uv = 9000000;
	pd_ua = 1500000;
	uv = 8820000;
	jc_raw = 110;
	bat_uv = 3800000;
	assert(tick(false, 0) == 500000);
}

static int ichg(void)
{
	return get(POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT);
}

static void full_pd(void)
{
	int i;

	setup_pd();
	assert(tick(true, 350) == 500000);
	assert(state.psy_usb_type == POWER_SUPPLY_USB_TYPE_PD);
	assert(tick(true, 1199) == 500000);
	assert(tick(true, 1) == 700000 && ichg() == 700000);
	for (i = 900000; i <= 1500000; i += 200000)
		assert(tick(true, 1000) == i && ichg() == i);
	assert(tick(true, 1000) == 1500000);
	assert(get(POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE) == 4450000);
}

static void check_pd(void)
{
	int i;

	/* Even the same adapter is a new contract after a Type-C change. */
	full_pd();
	pd_ua = 850000;
	assert(tick(true, 1) == 500000 && ichg() == 500000);
	assert(tick(true, 1200) == 700000 && ichg() == 700000);
	assert(tick(true, 1000) == 850000 && ichg() == 800000);
	pd_kind = POWER_SUPPLY_USB_TYPE_C;
	uv = 5000000;
	assert(tick(true, 20) == 500000 && ichg() == 500000);
	assert(tick(true, 2000) == 500000);
	assert(tick(true, 2000) == 1000000 && ichg() == 500000);
	full_pd();
	assert(!mt6360_charger_suspend(&dev));
	assert(ichg() == 500000 && get(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT) == 500000);
	assert(!mt6360_charger_resume(&dev));
	assert(tick(true, 1000) == 500000);
	full_pd();
	regs[0x3e7] = 0;
	assert(tick(false, 0) == 500000 && ichg() == 500000);
	assert(!state.pwr_rdy && state.psy_usb_type == POWER_SUPPLY_USB_TYPE_UNKNOWN);
	regs[0x3e7] = BIT(4);
	xm_status = 3;
	regs[0x327] = 2 << 4;
	pd_kind = POWER_SUPPLY_USB_TYPE_C;
	uv = 4800000;
	assert(tick(false, 100) == 500000 && tick(true, 350) == 500000);
	assert(tick(true, 3000) == 500000 && ichg() == 500000);
	assert(state.psy_usb_type == POWER_SUPPLY_USB_TYPE_SDP);
	puts("PASS fixed PD ramp, contract reduction, suspend, detach and host reconnect");

	full_pd();
	assert(!set(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, 890000));
	assert(get(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT) == 850000 && ichg() == 800000);
	assert(!set(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT, 300000));
	assert(get(POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT) == 300000 && ichg() == 500000);
	assert(tick(true, 1000) == 300000 && ichg() == 500000);
	for (i = 0; i < 33; i++) {
		full_pd();
		switch (i) {
		case 0: pd_present = false; break;
		case 1: pd_kind = POWER_SUPPLY_USB_TYPE_PD_PPS; break;
		case 2: pd_on = 0; break;
		case 3: pd_uv = 5000000; break;
		case 4: pd_ua = 500000; break;
		case 5: uv = 8249999; break;
		case 6: uv = 9750001; break;
		case 7: jc_raw = 139; break;
		case 8: jc_raw = 76; break;
		case 9: jc_raw = -1; break;
		case 10: temp = 500; break;
		case 11: temp = 149; break;
		case 12: bat_uv = 3499999; break;
		case 13: bat_uv = 4200000; break;
		case 14: health = 0; break;
		case 15: present = 0; break;
		case 16: regs[0x361] = 0x20; break;
		case 17: read_err = 0x361; break;
		case 18: regs[0x3e0] |= MT6360_MIVR_EVT_MASK; break;
		case 19: regs[0x3e0] |= MT6360_CHG_TREG_MASK; break;
		case 20: regs[0x311] |= MT6360_OPA_MODE_MASK; break;
		case 21: regs[0x312] = 0; break;
		case 22: regs[0x3e7] = 0; break;
		case 23: read_err = 0x361; break;
		case 24: regs[0x361] = 0; break;
		case 25: regs[0x314] = 56 << 1; break;
		case 26: supply_err = POWER_SUPPLY_PROP_CURRENT_NOW; break;
		case 27: adc_err = -EIO; break;
		case 28: unplug_adc = true; break;
		case 29: lose_pd = true; break;
		case 30: pd_uv = 12000000; break;
		case 31: pd_on = 2; break;
		case 32: pd_kind = POWER_SUPPLY_USB_TYPE_UNKNOWN; break;
		}
		assert(tick(true, 1000) == 500000 && ichg() == 500000);
		assert(state.psy_usb_type != POWER_SUPPLY_USB_TYPE_PD);
	}
	full_pd();
	assert(!set(POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT, 300000));
	assert(tick(true, 1000) == 1500000 && ichg() == 300000);
	pd_on = 0;
	assert(tick(true, 100) == 500000 && ichg() == 300000);
	full_pd();
	regs[0x317] = 1 << 2;
	assert(tick(true, 1000) == 1500000 && ichg() == 200000);
	pd_on = 0;
	assert(tick(true, 1000) == 500000 && ichg() == 200000);
	setup_pd();
	tick(true, 350);
	write_err = 0x317;
	assert(tick(true, 2000) == 500000 && ichg() == 500000);
	assert(!state.contract_ua);
	full_pd();
	write_err = 0x313;
	pd_on = 0;
	assert(tick(true, 1000) == 1500000 && ichg() == 500000);
	assert(delay_ms == 350);
	write_err = 0;
	assert(tick(true, 350) == 500000);
	puts("PASS 33 PD fault cases, stricter ICHG, failed writes and recovery");

	/* The stock 4.14 driver overrides D+/D- typing when PD is active.
	 * On J10 the 9 V PD charger reads XMUSB350 OCP (0x1) and BC1.2 SDP.
	 */
	{
		static const int xms[] = { -EIO, 0x105, 0x1, 0x3, 0x4, 0x6, 0x11, 0x0c };
		int k;

		for (k = 0; k < ARRAY_SIZE(xms); k++) {
			setup_pd();
			xm_status = xms[k];
			assert(tick(true, 350) == 500000);
			assert(state.psy_usb_type == POWER_SUPPLY_USB_TYPE_PD);
			assert(tick(true, 1199) == 500000);
			assert(tick(true, 1) == 700000 && ichg() == 700000);
		}
		/* Without a contract the BC1.2 veto remains. */
		setup_pd();
		xm_status = 0x105;
		pd_kind = POWER_SUPPLY_USB_TYPE_C;
		uv = 5000000;
		assert(tick(true, 2000) == 500000 && ichg() == 500000);

		/* A VBUS-edge IRQ during a live contract must not fall back
		 * to the BC1.2 SDP reading or drop the PD limit.
		 */
		full_pd();
		regs[0x327] = 2 << 4;
		xm_status = 0x1;
		i = events;
		xm_reads = 0;
		assert(tick(false, 0) == 1500000 && ichg() == 1500000);
		assert(state.psy_usb_type == POWER_SUPPLY_USB_TYPE_PD && events == i);
		assert(!xm_reads);
		assert(tick(true, 1000) == 1500000 && ichg() == 1500000);
		assert(state.psy_usb_type == POWER_SUPPLY_USB_TYPE_PD);
		pd_on = 0;
		assert(tick(false, 0) == 500000 && ichg() == 500000);

		/* PD ramps up to 49.9 C and stops at 50.0 C. */
		setup_pd();
		temp = 499;
		assert(tick(true, 350) == 500000 && state.psy_usb_type == POWER_SUPPLY_USB_TYPE_PD);
		temp = 500;
		assert(tick(true, 1000) == 500000 && state.psy_usb_type != POWER_SUPPLY_USB_TYPE_PD);
		/* A hot battery keeps PD off even when an IRQ sees a contract. */
		setup_pd();
		temp = 510;
		assert(tick(true, 350) == 500000);
		assert(state.psy_usb_type != POWER_SUPPLY_USB_TYPE_PD);
		i = events;
		assert(tick(false, 0) == 500000);
		assert(state.psy_usb_type != POWER_SUPPLY_USB_TYPE_PD && events == i);
	}
	puts("PASS PD contract overrides XMUSB350/BC1.2 typing, IRQ keeps live contract, no-contract veto retained");
}

int main(void)
{
	check_pd();
	check_input_adc();
	check_battery_status();
	check_types();
	check_faults();
	check_limits();
	check_ichg();
	return 0;
}
