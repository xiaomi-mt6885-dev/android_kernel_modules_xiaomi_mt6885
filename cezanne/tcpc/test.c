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
#define I2C_FUNC_SMBUS_READ_WORD_DATA 2
#define BIT(n) (1U << (n))
#define GENMASK(h, l) ((BIT((h) + 1) - 1) & ~(BIT(l) - 1))
#define FIELD_GET(mask, val) (((val) & (mask)) >> __builtin_ctz(mask))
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
static struct i2c_adapter adapter = {5};
static struct i2c_client client = {{&node, NULL}, &adapter, 0x4e, 0};
static int board = 1, enabled = 1, compat = 1, found = 1, busy, registered = 1, smbus = 1;
static int reads, node_refs, dev_refs, locked;
static int data[] = {0x29cf, 0x6360, 10, 1, 4, 0x32, 0x87, 0x20, 10, 1, 4, 0x32, 0x87, 0x20};
static int failure = -1;
static int of_machine_is_compatible(const char *s)
{
	assert(!strcmp(s, "xiaomi,cezanne"));
	return board;
}
static struct device_node *of_find_node_by_path(const char *s)
{
	assert(!strcmp(s, "/i2c5@11F00000/usb_type_c@4e"));
	node_refs++;
	return &node;
}
static void of_node_put(struct device_node *n) { assert(n == &node); node_refs--; }
static int of_device_is_available(struct device_node *n) { return enabled; }
static int of_device_is_compatible(struct device_node *n, const char *s)
{
	assert(!strcmp(s, "mediatek,usb_type_c"));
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
	assert(a == &adapter && cap == 3);
	return smbus;
}
static int sample(struct i2c_client *c, int reg, int word)
{
	const int allowed[] = {0, 2, 0x1a, 0x1d, 0x1e, 0x8f, 0x90, 0x9b,
			       0x1a, 0x1d, 0x1e, 0x8f, 0x90, 0x9b};
	int i = reads++;

	assert(c == &client && c->addr == 0x4e && c->adapter->nr == 5);
	assert(locked && node_refs == 1 && dev_refs == 1 && !c->dev.driver);
	assert(i < 14 && reg == allowed[i] && word == (i < 2));
	return failure == i ? -EREMOTEIO : data[i];
}
#define i2c_smbus_read_word_data(c, reg) sample(c, reg, 1)
#define i2c_smbus_read_byte_data(c, reg) sample(c, reg, 0)
#include "j10-tcpc.c"

static char buf[4096];
static void check(int error, int count)
{
	int ret;
	reads = 0;
	buf[0] = 0;
	ret = j10_ops.get(buf, NULL);
	assert(error ? (ret == error && !buf[0]) : (ret > 0 && ret == (int)strlen(buf)));
	assert(reads == count && !node_refs && !dev_refs && !locked);
}

static void check_rp(int role, int cc, int power, const char *rp)
{
	data[2] = data[8] = role;
	data[3] = data[9] = cc;
	data[4] = data[10] = power;
	check(0, 14);
	assert(strstr(buf, " rp=") && !strcmp(strstr(buf, " rp=") + 4, rp));
}

int main(void)
{
	const char * const adv[] = {"unknown\n", "default\n", "1.5A\n", "3A\n"};

	assert(!j10_init() && !reads);
	j10_exit();
	board = 0; assert(j10_init() == -ENODEV); check(-ENODEV, 0); board = 1;
	enabled = 0; check(-ENODEV, 0); enabled = 1;
	compat = 0; check(-ENODEV, 0); compat = 1;
	found = 0; check(-ENODEV, 0); found = 1;
	busy = 1; check(-EBUSY, 0); busy = 0;
	registered = 0; check(-ENODEV, 0); registered = 1;
	client.dev.driver = &client; check(-EBUSY, 0); client.dev.driver = NULL;
	client.dev.of_node = NULL; check(-ENODEV, 0); client.dev.of_node = &node;
	adapter.nr = 8; check(-ENODEV, 0); adapter.nr = 5;
	client.addr = 0x34; check(-ENODEV, 0); client.addr = 0x4e;
	client.flags = I2C_CLIENT_TEN; check(-ENODEV, 0);
	client.flags = I2C_CLIENT_PEC; check(-ENODEV, 0);
	client.flags = I2C_CLIENT_SCCB; check(-ENODEV, 0); client.flags = 0;
	smbus = 0; check(-EOPNOTSUPP, 0); smbus = 1;
	for (failure = 0; failure < 14; failure++)
		check(-EREMOTEIO, failure + 1);
	failure = -1;
	data[0] = 0xcf29; check(-ENODEV, 1); data[0] = 0x29cf;
	data[1] = 0x6063; check(-ENODEV, 2); data[1] = 0x6360;
	for (int i = 8; i < 14; i++) {
		data[i] ^= 1;
		check(-EAGAIN, 14);
		data[i] ^= 1;
	}

	for (int cc = 0; cc < 64; cc++) {
		int a = cc & 3, b = (cc >> 2) & 3;
		int rp = cc < 32 && !!a != !!b ? a + b : 0;

		check_rp(0x0a, cc, 4, adv[rp]);
		check_rp(0x05, cc, 4, adv[0]);
		check_rp(0x4a, cc, 4, adv[cc & 16 ? rp : 0]);
		check_rp(0x06, cc, 4, adv[a ? rp : 0]);
		check_rp(0x09, cc, 4, adv[b ? rp : 0]);
	}
	for (int power = 0; power < 256; power++)
		check_rp(0x0a, 1, power, adv[(power & 0xd4) == 4]);
	check_rp(0x0a, 0, 8, adv[0]);
	assert(strstr(buf, "vbus_det=1 vbus=0"));
	for (int mode = 0; mode < 256; mode++) {
		data[5] = data[11] = mode;
		check_rp(0x0a, 1, 12, adv[!!(mode & 0x20)]);
		data[5] = data[11] = 0x32;
		data[6] = data[12] = mode;
		check_rp(0x0a, 1, 12, adv[(mode & 0x8f) == 0x87]);
		assert(strstr(buf, mode & 8 ? "lpwr=1" : "lpwr=0"));
		assert(strstr(buf, mode & 2 ? "analog_det=1" : "analog_det=0"));
		data[6] = data[12] = 0x87;
		data[7] = data[13] = mode;
		check_rp(0x0a, 1, 12, adv[!(mode & 2)]);
		assert(strstr(buf, mode & 32 ? "st1_valid=1" : "st1_valid=0"));
		assert(strstr(buf, mode & 2 ? "safe0v=1" : "safe0v=0"));
		data[7] = data[13] = 0x20;
	}
	puts("PASS 320 CC, 256 power, 768 private, 086a, 14 bus failures, 6 transitions, 16 guards");
}
