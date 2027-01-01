// SPDX-License-Identifier: GPL-2.0-only
/* Exercise j10-torch.c against a locked MT6360 register map. One tick per ms. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "flashlight.h"

#define BIT(n) (1U << (n))
#define GENMASK(h, l) ((BIT((h) + 1) - 1) & ~(BIT(l) - 1))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define min_t(t, a, b) min((t)(a), (t)(b))
#define max_t(t, a, b) ((t)(a) > (t)(b) ? (t)(a) : (t)(b))
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define to_delayed_work(w) container_of(w, struct delayed_work, work)
#define msecs_to_jiffies(v) (v)
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define mod_delayed_work(q, w, d) do { assert(!shutdown); (w)->delay = (d); } while (0)
#define cancel_delayed_work_sync(w) ((w)->delay = 0)
#define platform_get_drvdata(p) ((p)->data)
#define usleep_range(a, b) ((void)0)
#define dev_err(...) assert(!"unexpected shutdown failure")
#define pr_warn_ratelimited(...) ((void)0)
#define pr_err_ratelimited(...) ((void)0)
#define dev_get_drvdata(d) ((d)->data)
#define mutex_lock(m) do { assert(!locked); locked = true; } while (0)
#define mutex_unlock(m) do { assert(locked); locked = false; } while (0)
#define __user
#define FMODE_WRITE 2
#define copy_from_user(d, s, n) (memcpy(d, s, n), 0)
#define copy_to_user copy_from_user
struct file { void *private_data; int f_mode; };
struct platform_device { void *data; };
struct device { void *data; };
struct kref {};
struct mutex {};
struct miscdevice {};
struct led_classdev {};
struct work_struct {};
struct delayed_work { struct work_struct work; unsigned long delay; };
enum led_brightness { LED_OFF, LED_FULL = 2047 };
struct regmap { unsigned int r[0x400]; int fail_read, fail_off, stuck; };
static unsigned long jiffies;
static bool locked, shutdown;

static int regmap_read(struct regmap *m, int reg, unsigned int *val)
{
	assert(locked);
	if (reg == m->fail_read)
		return -EIO;
	*val = m->r[reg];
	return 0;
}

static int regmap_update_bits(struct regmap *m, int reg, unsigned int mask, unsigned int val)
{
	assert(locked);
	if (reg == 0x37e) {
		assert(mask == 0xb && (!val || val == 0xa || val == 9));
		if (!val && m->fail_off) {
			m->fail_off--;
			return -EIO;
		}
	} else {
		assert((reg == 0x375 || reg == 0x379) && mask == 31);
		assert(val <= 6 && !(val & 1));
	}
	if (reg != m->stuck)
		m->r[reg] = (m->r[reg] & ~mask) | val;
	return 0;
}

#include "driver.inc"

static struct regmap bus;
static struct j10_torch t = { .active = -1, .ready = true, .map = &bus };
static struct device dev = { &t };

static void tick(unsigned long ms)
{
	assert(t.watch.delay == ms && t.active >= 0);
	jiffies += ms;
	t.watch.delay = 0;
	torch_watch(&t.watch.work);
}

static void off(void)
{
	assert(!locked && !t.owner && !t.stopping && !t.expires);
	assert(t.active == -1 && bus.r[0x37e] == 0x80);
}

static int request(struct file *f, unsigned int cmd, int arg)
{
	struct flashlight_user_arg a = { 1, 1, arg };

	return torch_ioctl(f, cmd, (unsigned long)&a);
}

static void fault(int ch, int reg, unsigned int bit)
{
	struct led_classdev *led = &t.leds[ch].led;
	unsigned int before = t.faults;

	bus.r[reg] = bit;
	assert(torch_led_set(led, LED_FULL) == -EIO);
	off();
	bus.r[reg] = 0;
	assert(!torch_led_set(led, LED_FULL));
	assert(bus.r[0x37e] == (ch ? 0x89 : 0x8a) && bus.r[0x375 + 4 * ch] == 6);
	assert(torch_led_get(led) && !torch_led_get(&t.leds[!ch].led));
	assert(torch_led_set(&t.leds[!ch].led, LED_FULL) == -EBUSY);
	bus.r[reg] = bit;
	tick(100);
	off();
	assert(t.faults == before + 2);
	bus.r[reg] = 0;
}

int main(void)
{
	struct j10_session a = { .torch = &t }, b = { .torch = &t };
	struct file owner = { &a, FMODE_WRITE }, other = { &b, FMODE_WRITE };
	struct led_classdev *led = &t.leds[0].led;
	struct platform_device pdev = { &t };

	for (int i = 0; i < 2; i++) {
		t.leds[i].torch = &t;
		t.leds[i].index = i;
	}
	bus.r[0x37e] = 0x84;
	assert(torch_led_set(led, LED_FULL) == -EBUSY && bus.r[0x37e] == 0x84);
	bus.r[0x37e] = 0x80;
	fault(0, 0x3e1, 8); /* VINOVP */
	fault(1, 0x3e9, 8); /* LVF */
	fault(0, 0x3e9, 0x80);
	fault(1, 0x3e9, 0x40);
	puts("PASS strobe exclusion, overvoltage, low voltage and both shorts");

	assert(!request(&owner, FLASHLIGHTIOC_X_SET_DRIVER, 1));
	assert(!request(&other, FLASHLIGHTIOC_X_SET_DRIVER, 1));
	assert(request(&owner, FLASH_IOC_SET_DUTY, 4) == -EINVAL);
	assert(!request(&owner, FLASH_IOC_SET_TIME_OUT_TIME_MS, 230));
	jiffies = ~0UL - 120;
	assert(!request(&owner, FLASH_IOC_SET_ONOFF, 1));
	assert(!bus.r[0x375] && torch_led_get(led));
	assert(request(&other, FLASH_IOC_SET_ONOFF, 1) == -EBUSY);
	assert(request(&other, FLASH_IOC_SET_ONOFF, 0) == -EBUSY);
	assert(torch_led_set(led, LED_FULL) == -EBUSY);
	assert(torch_led_set(&t.leds[1].led, LED_FULL) == -EBUSY);
	assert(!torch_led_set(led, LED_OFF) && t.owner == &owner);
	tick(100);
	tick(100);
	assert(torch_led_get(led));
	tick(30);
	off();
	puts("PASS file and LED ownership, channel exclusion and timeout across wrap");

	bus.stuck = 0x375;
	assert(torch_led_set(led, LED_FULL) == -EIO);
	off();
	bus.stuck = 0;
	assert(!torch_led_set(led, LED_FULL));
	bus.fail_read = 0x3e1;
	tick(100);
	off();
	bus.fail_read = 0;
	assert(!request(&owner, FLASH_IOC_SET_ONOFF, 1));
	bus.fail_off = 1;
	assert(request(&owner, FLASH_IOC_SET_ONOFF, 0) == -EIO);
	assert(t.stopping && !t.owner && torch_led_get(led));
	assert(torch_led_set(led, LED_FULL) == -EBUSY);
	bus.fail_off = 0;
	bus.stuck = 0x37e;
	tick(20);
	assert(t.stopping && torch_led_get(led));
	bus.stuck = 0;
	tick(20);
	off();
	assert(!torch_led_set(led, LED_FULL));
	bus.fail_off = 1;
	assert(torch_suspend(&dev) == -EIO && !t.suspended);
	tick(20);
	off();
	assert(!torch_led_set(led, LED_FULL));
	assert(!torch_suspend(&dev));
	off();
	assert(torch_led_set(led, LED_FULL) == -ENODEV);
	assert(!torch_resume(&dev) && !t.suspended);
	puts("PASS register faults, failed off retries and suspend");

	assert(!torch_led_set(led, LED_FULL));
	shutdown = true;
	t.ready = false;
	tick(100); /* A queued watch must not reschedule after detach. */
	assert(!t.watch.delay && bus.r[0x37e] == 0x8a);
	bus.fail_off = 9;
	torch_shutdown(&pdev);
	assert(!t.ready && !t.watch.delay && !bus.fail_off);
	off();
	puts("PASS shutdown recovers after nine write failures without requeue");
}
