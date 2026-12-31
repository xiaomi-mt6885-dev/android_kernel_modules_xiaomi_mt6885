// SPDX-License-Identifier: GPL-2.0-only
/* Mock the device lookup and bus. Exercise the exact staged module code. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define I2C_CLIENT_TEN 0x10
#define I2C_CLIENT_PEC 4
#define I2C_CLIENT_SCCB 0x9000
#define I2C_FUNC_SMBUS_READ_BYTE_DATA 1
#define sysfs_emit(buf, ...) snprintf(buf, 4096, __VA_ARGS__)
#define pr_info(...) ((void)0)
#define __init
#define __exit
#define module_init(x)
#define module_exit(x)
#define module_param_cb(name, ops, arg, mode) _Static_assert(mode == 0444, "status mode")
#define MODULE_PARM_DESC(...)
#define MODULE_LICENSE(...)
#define MODULE_DESCRIPTION(...)
struct kernel_param { int unused; };
struct kernel_param_ops { int (*get)(char *, const struct kernel_param *); };
struct device_node { int unused; };
struct device { struct device_node *of_node; void *driver; };
struct i2c_adapter { int nr; };
struct i2c_client { struct device dev; struct i2c_adapter *adapter; int addr, flags; };

static struct device_node node;
static struct i2c_adapter adapter = {9};
static struct i2c_client client = {{&node, NULL}, &adapter, 0x66, 0};
static int board = 1, enabled = 1, compat = 1, found = 1, busy, registered = 1, smbus = 1;
static int reads, node_refs, dev_refs, locked;
static int data[] = {0x00, 0x80, 0x06, 0xa5};
static int failure = -1;
static int of_machine_is_compatible(const char *s)
{
	assert(!strcmp(s, "xiaomi,cezanne"));
	return board;
}
static struct device_node *of_find_node_by_path(const char *s)
{
	assert(!strcmp(s, "/i2c9@11CB1000/bq2597x-standalone@66"));
	node_refs++;
	return &node;
}
static void of_node_put(struct device_node *n) { assert(n == &node); node_refs--; }
static int of_device_is_available(struct device_node *n) { return enabled; }
static int of_device_is_compatible(struct device_node *n, const char *s)
{
	assert(!strcmp(s, "ti,bq2597x-standalone"));
	return compat;
}
static struct i2c_client *of_find_i2c_device_by_node(struct device_node *n)
{
	if (!found)
		return NULL;
	dev_refs++;
	return &client;
}
static void put_device(struct device *d) { assert(d == &client.dev); dev_refs--; }
static int device_trylock(struct device *d) { locked = !busy; return locked; }
static void device_unlock(struct device *d) { assert(locked); locked = 0; }
static int device_is_registered(struct device *d) { return registered; }
static int i2c_check_functionality(struct i2c_adapter *a, int cap)
{
	assert(a == &adapter && cap == 1);
	return smbus;
}
static int i2c_smbus_read_byte_data(struct i2c_client *c, int reg)
{
	const int allowed[] = {0x13, 0x0c, 0x0d, 0x10};
	int i = reads++;
	assert(c == &client && c->addr == 0x66 && c->adapter->nr == 9);
	assert(locked && node_refs == 1 && dev_refs == 1 && !c->dev.driver);
	assert(i < 4 && reg == allowed[i]);
	return failure == i ? -EREMOTEIO : data[i];
}
#include "j10-bq2597x.c"

static char buf[4096];
static void check(int error, int count)
{
	int ret;
	reads = 0;
	buf[0] = 0;
	ret = pump_ops.get(buf, NULL);
	assert(error ? (ret == error && !buf[0]) : (ret > 0 && ret == (int)strlen(buf)));
	assert(reads == count && !node_refs && !dev_refs && !locked);
}

int main(void)
{
	const char *bits[] = {"bat_ovp", "bat_ocp", "bus_ovp", "bus_ocp",
			      "ts_alarm", "ts_bat_fault", "ts_bus_fault", "die_alarm"};
	char field[64];
	int i, j;
	assert(!pump_init() && reads == 4);
	pump_exit();
	board = 0; check(-ENODEV, 0); board = 1;
	enabled = 0; check(-ENODEV, 0); enabled = 1;
	compat = 0; check(-ENODEV, 0); compat = 1;
	found = 0; check(-ENODEV, 0); found = 1;
	busy = 1; check(-EBUSY, 0); busy = 0;
	registered = 0; check(-ENODEV, 0); registered = 1;
	client.dev.driver = &client; check(-EBUSY, 0); client.dev.driver = NULL;
	client.dev.of_node = NULL; check(-ENODEV, 0); client.dev.of_node = &node;
	adapter.nr = 8; check(-ENODEV, 0); adapter.nr = 9;
	client.addr = 0x65; check(-ENODEV, 0); client.addr = 0x66;
	client.flags = I2C_CLIENT_TEN; check(-ENODEV, 0); client.flags = 0;
	smbus = 0; check(-EOPNOTSUPP, 0); smbus = 1;
	for (failure = 0; failure < 4; failure++)
		check(-EREMOTEIO, failure + 1);
	failure = -1;
	for (i = 0; i < 256; i++) {
		data[0] = i;
		if (i == 0 || i == 0x10 || i == 0x16) {
			check(0, 4);
			assert(strstr(buf, i == 0 ? "SC8551" : i == 0x10 ? "BQ25970" : "BQ25968"));
		} else {
			check(-ENODEV, 1);
		}
	}
	data[0] = 0x10;
	for (i = 0; i < 256; i++) {
		data[1] = i;
		if (i & 0x60) {
			check(-ENODEV, 2);
		} else {
			check(0, 4);
			assert(strstr(buf, i & 0x80 ? "charge_en=1" : "charge_en=0"));
		}
	}
	data[1] = 0;
	for (i = 0; i < 256; i++) {
		data[2] = data[3] = i;
		check(0, 4);
		assert(strstr(buf, i & 4 ? "adapter=1" : "adapter=0"));
		assert(strstr(buf, i & 2 ? "battery=1" : "battery=0"));
		for (j = 0; j < 8; j++) {
			snprintf(field, sizeof(field), "%s=%d", bits[j], !!(i & (128 >> j)));
			assert(strstr(buf, field));
		}
	}
	puts("PASS 256 IDs, 256 controls, 256 status/fault patterns, 4 bus failures, 12 early exits");
}
