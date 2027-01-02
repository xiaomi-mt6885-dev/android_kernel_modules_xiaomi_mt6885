// SPDX-License-Identifier: GPL-2.0-only
/* Mock only. No hardware, kernel device files or real ioctls. */
#include <assert.h>
#include <errno.h>
#include <linux/types.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/epoll.h>
#include "travel.h"
#define STILL STOCK_STILL
#define SPEEDUP STOCK_SPEEDUP
#define SLOWDOWN STOCK_SLOWDOWN
#define STOP STOCK_STOP
#include "drv8846.h"
#undef STILL
#undef SPEEDUP
#undef SLOWDOWN
#undef STOP

typedef int64_t s64;
typedef unsigned int __poll_t;
typedef int poll_table;
struct device { void *p; };
struct device_attribute;
struct file { void *private_data; };
struct drv8846_soc_ctrl { struct drv8846_private_data pdata; };
struct motor {
	bool lock, removed, done;
	int state, fault;
	struct motion move;
	s64 deadline;
};
#define __user
#define PAGE_SIZE 4096
#define dev_get_drvdata(dev) ((dev)->p)
#define sysfs_emit(buf, ...) snprintf(buf, PAGE_SIZE, __VA_ARGS__)
#define ktime_ms_delta(a, b) ((a) - (b))
#define ktime_get() 123
#define max_t(type, a, b) ((type)(a) > (type)(b) ? (type)(a) : (type)(b))
#define poll_wait(file, w, table) ((void)0)
static void mutex_lock(bool *held) { assert(!*held); *held = true; }
static void mutex_unlock(bool *held) { assert(*held); *held = false; }

static size_t accessible, requested;
static int starts;
static int copy_user(void *dst, const void *src, size_t n)
{
	requested = n;
	memcpy(dst, src, accessible >= n ? n : accessible);
	return accessible < n;
}
#define copy_from_user copy_user
#define copy_to_user copy_user
static int start_locked(struct motor *m, const struct motion *move, bool automatic)
{
	assert(m->lock && !m->removed);
	++starts;
	if (plan(move, automatic))
		return -EINVAL;
	m->move = *move;
	m->state = automatic ? SPEEDUP : STILL;
	return 0;
}
#include "stock.inc"
#include "actual.inc"

static void compare(struct motor *m)
{
	struct drv8846_soc_ctrl stock = { .pdata = {
		.speed_period = m->move.fast_ns, .speed_duration = m->move.fast_ms,
		.slow_period = m->move.slow_ns, .slow_duration = m->move.slow_ms,
	} };
	struct device orig = { &stock }, ours = { m };
	char a[PAGE_SIZE], b[PAGE_SIZE];

	assert(drv8846_debug_show(&orig, NULL, a) == debug_show(&ours, NULL, b));
	assert(!strcmp(a, b) && !m->lock);
	assert(drv8846_tuning_show(&orig, NULL, a) == tuning_show(&ours, NULL, b));
	assert(!strcmp(a, b) && !m->lock);
}

int main(void)
{
	const unsigned int commands[] = {
		SET_AUTO(motor32), SET_AUTO(motor64), SET_MANUAL(motor32), SET_MANUAL(motor64),
		GET_TIME(motor32), GET_TIME(motor64), GET_STATE(motor32), GET_STATE(motor64)
	};
	struct motor m = {};
	struct file fp = { &m };
	struct device dev = { &m };
	struct motion input = { 1, 311, FAST_NS, 70, SLOW_NS };
	union { struct motor32 b; struct motor64 a; } data;
	unsigned long arg = (unsigned long)&data;
	unsigned int i;
	int before;
	char buf[PAGE_SIZE];

	assert(sizeof(struct motor32) == 28 && sizeof(struct motor64) == 40);
	assert(GET_TIME(motor32) == 0x801c4477 && SET_MANUAL(motor32) == 0x401c4469);
	assert(!strcmp(DRV8846_CLASS_NAME, "drv8846") && !strcmp(DRV8846_DRV_NAME, "ti-drv8846"));
	compare(&m);
	for (i = 0; i < 607; i++) {
		m.move = (struct motion){0, i, FAST_NS, 606 - i, SLOW_NS};
		compare(&m);
	}
	m.deadline = 222;
	for (i = 0; i < sizeof(commands) / sizeof(*commands); i++) {
		unsigned int cmd = commands[i], len = _IOC_SIZE(cmd);
		bool set = i < 4;

		before = starts;
		memset(&data, 0xff, sizeof(data));
		memcpy(&data, &input, sizeof(input));
		for (accessible = 0; accessible < len; accessible++) {
			assert(motor_ioctl(&fp, cmd, arg) == -EFAULT);
			assert(requested == len && starts == before && !m.lock);
		}
		assert(!motor_ioctl(&fp, cmd, arg));
		assert(!m.lock && requested == len && starts == before + set);
		assert(!memcmp(&m.move, &input, sizeof(input)));
		assert(m.state == (i < 2 ? SPEEDUP : STILL));
		if (!set && len == 28)
			assert(data.b.left_ms == 99 && data.b.state == STILL);
		if (!set && len == 40)
			assert(data.a.left_ms == 99 && data.a.state == STILL &&
			       !data.a.pad0 && !data.a.pad1);
		compare(&m);
	}
	before = starts;
	assert(motor_ioctl(&fp, _IOW('D', 104, struct motion), arg) == -ENOTTY);
	assert(motor_ioctl(&fp, _IOW('M', 104, struct motor64), arg) == -ENOTTY);
	m.done = true;
	assert(motor_poll(&fp, NULL) == (EPOLLIN | EPOLLRDNORM));
	assert(!motor_poll(&fp, NULL));
	m.done = true;
	m.fault = -EIO;
	assert(motor_poll(&fp, NULL) == EPOLLERR);
	m.removed = true;
	assert(motor_poll(&fp, NULL) == (EPOLLERR | EPOLLHUP));
	assert(debug_show(&dev, NULL, buf) == -ENODEV);
	assert(tuning_show(&dev, NULL, buf) == -ENODEV);
	assert(motor_ioctl(&fp, SET_AUTO(motor64), arg) == -ENODEV);
	assert(motor_ioctl(&fp, GET_STATE(motor64), arg) == -ENODEV);
	assert(!m.lock && starts == before);
	puts("PASS 616 stock debug/tuning pairs, 8 native/compat ioctls, 272 truncated copies, poll, removal");
}
