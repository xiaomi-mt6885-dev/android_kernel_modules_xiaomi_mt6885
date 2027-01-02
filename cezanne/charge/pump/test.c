// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the real power_supply driver against a strict, read-only I2C fixture. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int16_t s16;
#define swab16 __builtin_bswap16
#define ARRAY_SIZE(a) (sizeof(a) / sizeof(*(a)))
#define I2C_CLIENT_TEN 0x10
#define I2C_CLIENT_PEC 4
#define I2C_CLIENT_SCCB 0x9000
#define I2C_FUNC_SMBUS_READ_BYTE_DATA 1
#define I2C_FUNC_SMBUS_READ_WORD_DATA 2
#define GFP_KERNEL 0
#define sysfs_emit(buf, ...) snprintf(buf, 4096, __VA_ARGS__)
#define pm_sleep_ptr(x) (x)
#define MODULE_LICENSE(x)
#define MODULE_DESCRIPTION(x)
#define module_i2c_driver(x)
#define PTR_ERR_OR_ZERO(x) ((x) == &supply ? 0 : -EIO)
struct device_node { int unused; };
struct device { struct device_node *of_node; void *data; };
struct i2c_adapter { int nr; };
struct i2c_client { struct device dev; struct i2c_adapter *adapter; int addr, flags; };
struct device_attribute { struct attribute { int unused; } attr;
	ssize_t (*show)(struct device *, struct device_attribute *, char *); };
struct attribute_group { struct attribute **attrs; };
#define DEVICE_ATTR_ADMIN_RO(k) struct device_attribute dev_attr_##k = { .show = k##_show }
#define ATTRIBUTE_GROUPS(k) static const struct attribute_group k##_group = { k##_attrs }; \
	static const struct attribute_group *k##_groups[] = { &k##_group, NULL }
struct dev_pm_ops { int (*prepare)(struct device *); void (*complete)(struct device *); };
struct of_device_id { const char *compatible; };
struct i2c_driver {
	struct { const char *name; const struct of_device_id *of_match_table;
		 const struct dev_pm_ops *pm; } driver;
	int (*probe)(struct i2c_client *);
};
enum power_supply_property { POWER_SUPPLY_PROP_MODEL_NAME, POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_PRESENT, POWER_SUPPLY_PROP_VOLTAGE_NOW, POWER_SUPPLY_PROP_CURRENT_NOW };
enum { POWER_SUPPLY_TYPE_UNKNOWN, POWER_SUPPLY_HEALTH_GOOD, POWER_SUPPLY_HEALTH_OVERCURRENT,
	POWER_SUPPLY_HEALTH_OVERVOLTAGE, POWER_SUPPLY_HEALTH_OVERHEAT, POWER_SUPPLY_HEALTH_UNSPEC_FAILURE };
union power_supply_propval { int intval; const char *strval; };
struct power_supply { struct device dev; void *priv; };
struct power_supply_config { const struct attribute_group **attr_grp; bool no_wakeup_source; void *drv_data; };
struct power_supply_desc {
	const char *name;
	int type;
	int (*get_property)(struct power_supply *, enum power_supply_property, union power_supply_propval *);
	const enum power_supply_property *properties;
	unsigned int num_properties;
	bool no_thermal;
};
struct mutex { bool locked; };
static void mutex_init(struct mutex *m) { m->locked = false; }
static void mutex_lock(struct mutex *m) { assert(!m->locked); m->locked = true; }
static void mutex_unlock(struct mutex *m) { assert(m->locked); m->locked = false; }
static struct device_node node;
static struct i2c_adapter adapter = { 9 };
static struct i2c_client client = { { &node, NULL }, &adapter, 0x66, 0 };
static struct power_supply supply;
static int refs, busy, registrations, reads, words, failure, change, caps = 3;
static int data[256] = { [0x13] = 0x16, [0x0d] = 6, [0x2b] = 2 };
static u32 sense = 5;
static bool board = true;
static void *devm_kzalloc(struct device *dev, size_t size, int flags) { return calloc(1, size); }
static int of_machine_is_compatible(const char *s) { return board; }
static struct device_node *of_find_node_by_path(const char *s)
{
	assert(!strcmp(s, "/i2c9@11CB1000/bq2597x-standalone@66"));
	++refs;
	return &node;
}
static void of_node_put(struct device_node *np) { assert(np == &node); --refs; }
static int of_device_is_available(struct device_node *np) { return np == &node; }
static int of_device_is_compatible(struct device_node *np, const char *s)
{
	return !strcmp(s, "ti,bq2597x-standalone");
}
static int of_property_read_u32(struct device_node *np, const char *s, u32 *value)
{
	assert(!strcmp(s, "ti,bq2597x,sense-resistor-mohm"));
	*value = sense;
	return 0;
}
static void i2c_set_clientdata(struct i2c_client *c, void *p) { c->dev.data = p; }
static void *dev_get_drvdata(struct device *dev) { return dev->data; }
static void *power_supply_get_drvdata(struct power_supply *psy) { return psy->priv; }
static struct power_supply *power_supply_get_by_name(const char *name)
{
	assert(!strcmp(name, "bq2597x-standalone"));
	if (busy || registrations) {
		++refs;
		return &supply;
	}
	return NULL;
}
static void power_supply_put(struct power_supply *psy) { assert(psy == &supply); --refs; }
static struct power_supply *devm_power_supply_register(struct device *dev,
		const struct power_supply_desc *desc, const struct power_supply_config *cfg)
{
	assert(dev == &client.dev && cfg->drv_data == dev->data);
	assert(cfg->attr_grp && cfg->no_wakeup_source && desc->no_thermal);
	assert(!strcmp(desc->name, "bq2597x-standalone") && desc->num_properties == 5);
	assert(desc->type == POWER_SUPPLY_TYPE_UNKNOWN && !registrations++);
	supply.priv = cfg->drv_data;
	supply.dev.data = &supply;
	return &supply;
}
static int i2c_check_functionality(struct i2c_adapter *a, int cap) { return caps & cap; }
static int i2c_smbus_read_byte_data(struct i2c_client *c, int reg)
{
	assert(c == &client && c->addr == 0x66 && c->adapter->nr == 9);
	assert(reg == 0x13 || reg == 0x0c || reg == 0x0d || reg == 0x10 ||
	       reg == 0x14 || reg == 0x15 || reg == 0x2b);
	if (++reads == failure)
		return -EREMOTEIO;
	return data[reg] ^ (words && reg == change ? 0x10 : 0);
}
static int i2c_smbus_read_word_data(struct i2c_client *c, int reg)
{
	assert(reg == 0x16 || reg == 0x18 || reg == 0x1e || reg == 0x20 || reg == 0x26);
	++words;
	return ++reads == failure ? -EREMOTEIO : data[reg];
}

#include "j10-bq25968.c"

struct bq2597x { int chip_vendor, reg; u16 word; };
static int bq2597x_read_word(struct bq2597x *bq, int reg, u16 *value)
{
	assert(reg == bq->reg);
	*value = bq->word;
	return 0;
}
#define SC8551 1
#define kernel_neon_begin() abort()
#define kernel_neon_end() abort()
static int sc8551_adc_lsb[9];
#include "stock-adc.h"

static void conversion(void)
{
	static const int ids[] = { ADC_IBUS, ADC_VBUS, ADC_VBAT, ADC_IBAT, ADC_TDIE };
	unsigned int ch, i;
	struct bq2597x orig = {};

	for (ch = 0; ch < ARRAY_SIZE(ids); ++ch) {
		orig.reg = channels[ch].reg;
		for (i = 0; i <= 65535; ++i) {
			int raw, got = 123456, ret;
			orig.word = i;
			assert(!bq2597x_get_adc_data(&orig, ids[ch], &raw));
			ret = j10_decode_adc(ch, i, &got);
			if (raw == -32768 || raw == 32767 || raw == -1 ||
			    (ch == J10_TDIE && (raw < -80 || raw > 300)) ||
			    ((ch == J10_VBUS || ch == J10_VBAT) && raw <= 0))
				assert(ret == -ENODATA && got == 123456);
			else
				assert(!ret && got == raw * (ch == J10_TDIE ? 5 : 1000));
		}
	}
	puts("PASS 327680 BQ25968 ADC codes vs 4.14 word conversion and validity bounds");
}

static int measure(unsigned int ch, int error, int count)
{
	int result = 1234;

	reads = words = 0;
	assert(j10_measure(supply.priv, ch, &result) == error);
	assert(words == count);
	if (error)
		assert(result == 1234);
	else
		assert(result == (ch == J10_TDIE ? 250 : 50000));
	return reads;
}

int main(void)
{
	unsigned int ch, i;
	int n, j;
	union power_supply_propval v;
	char buf[4096];
	int (*probe)(struct i2c_client *) = j10_driver.probe;

	board = false; assert(probe(&client) == -ENODEV); board = true;
	busy = 1; assert(probe(&client) == -EBUSY); busy = 0;
	sense = 2; assert(probe(&client) == -ENODEV); sense = 5;
	adapter.nr = 8; assert(probe(&client) == -ENODEV); adapter.nr = 9;
	client.addr = 0x65; assert(probe(&client) == -ENODEV); client.addr = 0x66;
	assert(!refs && !reads);
	for (i = 0; i < 256; ++i) {
		if (i == 0x16)
			continue;
		data[0x13] = i;
		assert(probe(&client) == -ENODEV);
	}
	data[0x13] = 0x16;
	data[0x0c] = 0x20; assert(probe(&client) == -ENODEV); data[0x0c] = 0;
	assert(!probe(&client) && registrations == 1);
	assert(probe(&client) == -EBUSY && !refs);
	assert(live_status_show(&supply.dev, NULL, buf) > 0);
	assert(strstr(buf, "charge_en=0 adapter=1 battery=1 int_stat=0x06 fault_stat=0x00"));
	assert(!j10_get(&supply, POWER_SUPPLY_PROP_MODEL_NAME, &v) && !strcmp(v.strval, "BQ25968"));
	assert(!j10_get(&supply, POWER_SUPPLY_PROP_PRESENT, &v) && v.intval == 1);
	assert(j10_get(&supply, POWER_SUPPLY_PROP_VOLTAGE_NOW, &v) == -ENODATA && !words);
	for (i = 0; i < 256; ++i) {
		data[0x10] = i;
		assert(!j10_get(&supply, POWER_SUPPLY_PROP_HEALTH, &v));
		assert(v.intval == (i & 0xa0 ? POWER_SUPPLY_HEALTH_OVERVOLTAGE :
			i & 0x50 ? POWER_SUPPLY_HEALTH_OVERCURRENT :
			i & 1 ? POWER_SUPPLY_HEALTH_OVERHEAT :
			i ? POWER_SUPPLY_HEALTH_UNSPEC_FAILURE : POWER_SUPPLY_HEALTH_GOOD));
	}
	data[0x10] = 0;
	puts("PASS board, DT, duplicate supply, 256 IDs, 256 fault patterns, historical idle sample");
	for (ch = 0; ch < ARRAY_SIZE(channels); ++ch) {
		data[channels[ch].reg] = swab16(50);
		data[0x0d] = 6; data[0x14] = 0x80; measure(ch, -ENODATA, 0);
		data[0x0d] = 7; data[0x14] = 0; measure(ch, -ENODATA, 0);
		data[0x14] = 0xc0; measure(ch, -ENODATA, 0);
		data[0x14] = 0x80; data[ch ? 0x15 : 0x14] |= channels[ch].disable;
		measure(ch, -ENODATA, 0);
		data[0x14] = 0x80; data[0x15] = 0;
		if (ch == J10_IBAT) {
			data[0x2b] = 0; measure(ch, -ENODATA, 0); data[0x2b] = 2;
		}
		if (ch == J10_TDIE) {
			data[0x0c] = 1; measure(ch, -ENODATA, 0); data[0x0c] = 0;
		} else {
			data[0x0d] &= ~channels[ch].present;
			measure(ch, -ENODATA, 0);
			data[0x0d] = 7;
		}
		caps = 1; assert(!measure(ch, -ENODATA, 0)); caps = 3;
		change = 0x10; measure(ch, -ENODATA, 1); change = 0;
		change = 0x14; measure(ch, -ENODATA, 1); change = 0;
		n = measure(ch, 0, 1);
		for (j = 1; j <= n; ++j) {
			failure = j;
			assert(measure(ch, -EREMOTEIO, j > n / 2) == j);
		}
		failure = 0;
	}
	assert(!j10_get(&supply, POWER_SUPPLY_PROP_VOLTAGE_NOW, &v) && v.intval == 50000);
	assert(!j10_get(&supply, POWER_SUPPLY_PROP_CURRENT_NOW, &v) && v.intval == 50000);
	assert(!j10_pm.prepare(&client.dev));
	assert(!measure(J10_VBUS, -ENODATA, 0));
	assert(j10_get(&supply, POWER_SUPPLY_PROP_PRESENT, &v) == -ENODATA && !reads);
	j10_pm.complete(&client.dev);
	measure(J10_VBUS, 0, 1);
	assert(!measure(99, -EINVAL, 0));
	free(supply.priv);
	puts("PASS five channels, all power guards, before/after changes, read faults and suspend");
	conversion();
	return 0;
}
