// SPDX-License-Identifier: GPL-2.0-only
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "reference.h"
#include "main-abi.h"
#include "af-core.h"
#include "af-abi.h"

_Static_assert(AFIOC_G_MOTORINFO == J10_AF_INFO && AFIOC_T_MOVETO == J10_AF_MOVE &&
	       AFIOC_T_SETINFPOS == J10_AF_INF && AFIOC_T_SETMACROPOS == J10_AF_MACRO &&
	       AFIOC_S_SETDRVNAME == J10_AF_MODEL && AFIOC_S_SETPOWERDOWN == J10_AF_PARK &&
	       AFIOC_S_SETPOWERCTRL == J10_AF_POWER && AFIOC_S_SETDRVINIT == J10_AF_INIT &&
	       AFIOC_G_GETDRVNAME == J10_AF_GETMODEL, "incompatible lens commands");
_Static_assert(offsetof(struct stAF_MotorInfo, bIsSupportSR) ==
	       offsetof(struct j10_motor_info, sr), "incompatible lens status");

extern void main_DW9800AF(int), main_DW9714AF(int), sub2_DW9800AF(int), sub2_DW9714AF(int);
static void (*const reference[])(int) = {
	main_DW9800AF, sub2_DW9800AF, main_DW9714AF, sub2_DW9714AF,
};
static struct record {
	unsigned int delay, size;
	u8 data[3];
} logbuf[128];
static int used, writes, checks, power_fail, fault, short_write;
static int make_write(const void *data, unsigned int n)
{
	assert(used < 128 && (n == 2 || n == 3));
	logbuf[used] = (struct record){ .size = n };
	memcpy(logbuf[used++].data, data, n);
	if (fault == ++writes)
		return short_write ? (int)n - 1 : -ENXIO;
	return n;
}
int stock_send(struct i2c_client *client, const char *data, unsigned int len)
{
	assert(client->addr == AF_ADDR);
	return make_write(data, len);
}
void stock_delay(unsigned int us)
{
	assert(used < 128);
	logbuf[used++] = (struct record){ .delay = us };
}
static int af_power_check(void *s)
{
	return power_fail == ++checks ? -EHOSTDOWN : 0;
}
static int af_write(void *s, const u8 *data, unsigned int len)
{
	return make_write(data, len);
}
static void af_wait(void *s, unsigned int usec)
{
	stock_delay(usec);
}

struct j10_af {
	int lock, misc, adapter;
	bool open, suspended;
	void *wire;
	const char *model;
	struct af_state af;
};
struct device { struct j10_af *s; };
#define dev_get_drvdata(dev) ((dev)->s)
#define __user
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define mutex_lock(p) assert(!(*(p))++)
#define mutex_unlock(p) assert(!--(*(p)))
#define copy_from_user(d,s,n) ((s) ? (memcpy(d,s,n), 0) : 1)
#define copy_to_user(d,s,n) ((d) ? (memcpy(d,s,n), 0) : 1)
#define strscpy(d,s,n) snprintf((char *)(d),n,"%s",s)
#include "handlers.h"

static void reset(void)
{
	used = writes = checks = power_fail = fault = short_write = 0;
}

static void cover_ioctls(int mode)
{
	struct j10_af s = {
		.wire = &s, .adapter = mode & 1 ? 8 : 2,
		.model = mode < 2 ? AFDRV_DW9800AF : AFDRV_DW9714AF,
	};
	struct device dev = { &s };
	struct file file = { &s.misc }, other = { &s.misc };
	struct j10_motor_name name = { "WRONG" };
	struct j10_motor_info info;
#define CALL(cmd, arg) af_ioctl(&file,cmd,(unsigned long)(arg))
	reset();
	assert(!af_open(NULL, &file) && af_open(NULL, &other) == -EBUSY);
	assert(CALL(J10_AF_INFO, &info) == -ENODATA);
	assert(CALL(J10_AF_MODEL, NULL) == -EFAULT);
	assert(CALL(J10_AF_MODEL, &name) == -ENODEV);
	assert(CALL(J10_AF_POWER, 1) == -ENODEV);
	assert(CALL(J10_AF_MOVE, 10) == -EHOSTDOWN);
	assert(CALL(0x789, 0) == -ENOTTY && !writes && !checks);
	strcpy(name.name, s.model);
	assert(CALL(J10_AF_GETMODEL, &name) == 1);
	assert(!strcmp(name.name, mode < 2 ? "dw9800af" : "dw9714af"));
	assert(CALL(J10_AF_MODEL, &name) == -ENODEV);
	strcpy(name.name, s.model);
	assert(CALL(J10_AF_MODEL, &name) == 1);
	assert(CALL(J10_AF_POWER, 2) == -EINVAL);
	assert(!CALL(J10_AF_POWER, 1) && !writes && checks == 2);
	assert(used == 1 && logbuf[0].delay == 5000);
	assert(!CALL(J10_AF_INF, 100) && !CALL(J10_AF_MACRO, 800));
	assert(CALL(J10_AF_INF, 801) == -EINVAL && CALL(J10_AF_MACRO, 99) == -EINVAL);
	assert(CALL(J10_AF_MOVE, ULONG_MAX) == -EINVAL && CALL(J10_AF_MOVE, 99) == -EINVAL);
	assert(CALL(J10_AF_MOVE, 801) == -EINVAL && !writes);
	assert(!CALL(J10_AF_MOVE, 512) && !CALL(J10_AF_INFO, &info));
	assert(info.position == 512 && info.macro == 800 && info.inf == 100);
	assert(info.opened && !info.moving && !info.sr && !info.reserved);
	int n = writes;
	assert(!CALL(J10_AF_MOVE, 512) && writes == n + (mode != 1));
	assert(!CALL(J10_AF_PARK, 1) && CALL(J10_AF_MOVE, 100) == -EHOSTDOWN);
	assert(!CALL(J10_AF_POWER, 1) && !CALL(J10_AF_MOVE, 600));
	n = writes;
	assert(!af_sleep(&dev) && CALL(J10_AF_MOVE, 700) == -EHOSTDOWN);
	assert(!af_wake(&dev) && CALL(J10_AF_MOVE, 700) == -EHOSTDOWN);
	assert(!CALL(J10_AF_INIT, 0) && !CALL(J10_AF_POWER, 0));
	s.wire = NULL;
	assert(CALL(J10_AF_INFO, &info) == -ENODEV);
	assert(!af_release(NULL, &file) && writes == n);
#undef CALL
}

static const struct af_transport bus = {
	.power = af_power_check, .send = af_write, .delay = af_wait,
};

static int cycle(struct af_state *s, int position)
{
	int ret = af_move(s, &bus, position);
	return ret ? ret : af_park(s, &bus);
}

int main(void)
{
	int errors = 0;

	for (int mode = 0; mode < 4; ++mode) {
		struct af_state init = {
			.model = mode < 2 ? AF_9800 : AF_9714,
			.powered = true, .macro = AF_DAC_MAX, .sub2 = mode & 1,
		};
		cover_ioctls(mode);
		for (int i = 0; i < 1024; ++i) {
			struct record original[128];
			struct af_state state = init;
			reset();
			reference[mode](i);
			int n = used;
			memcpy(original, logbuf, sizeof(original));
			reset();
			assert(!cycle(&state, i));
			assert(!state.powered && !state.known);
			assert(!memcmp(original, logbuf, n * sizeof(*original)));
			if (mode < 2 && i == AF_NEUTRAL) {
				assert(used == n + 1 && logbuf[n].size == 3);
				assert(!memcmp(logbuf[n].data, (u8[]){3, 2, 0}, 3));
			} else {
				assert(used == n);
			}
			int wc = writes, pc = checks;
			for (int j = 1; j <= wc; ++j) {
				for (int k = 0; k < 2; ++k) {
					reset();
					fault = j;
					short_write = k;
					state = init;
					assert(cycle(&state, i) == (k ? -EIO : -ENXIO));
					assert(!state.powered && !state.known && writes == j);
					++errors;
				}
			}
			for (int j = 1; j <= pc; ++j) {
				reset();
				power_fail = j;
				state = init;
				assert(cycle(&state, i) == -EHOSTDOWN);
				assert(!state.powered && !state.known && checks == j);
				++errors;
			}
		}
	}
	for (int sub = 0; sub < 2; ++sub) {
		u32 mask = 1U << (sub ? 5 : 6);
		for (int v = 0; v <= 255; ++v) {
			for (u32 en = 0; en <= 255; ++en) {
				bool match = (en & mask) && v == 179;
				assert(!af_voltage(sub, en, v, en) == match);
				assert(af_voltage(sub, en, v, en & ~mask) == -EHOSTDOWN);
			}
		}
	}
	printf("PASS 4096 4.14 move/park traces, two documented initial 512 corrections, %d transfer and power faults\n", errors);
	puts("PASS explicit model, exclusive open, 9 ioctls, DAC limits, suspend, close, detach, 131072 FAN selector/enable cases");
	return 0;
}
