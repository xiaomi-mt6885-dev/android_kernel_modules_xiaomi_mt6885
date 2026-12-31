// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <limits.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>

typedef uint8_t u8;
typedef uint32_t u32;
#include "goodix-abi.h"
static_assert(sizeof(struct gf_ioc_chip_info) == 8);
/* ABI */

struct TEEC_UUID {
	uint32_t timeLow;
	uint16_t mid, hi;
	uint8_t node[8];
};
static struct TEEC_UUID stock_goodix = /* STOCK UUID */;
static struct TEEC_UUID uuid_fp = /* DEFAULT UUID */;
#define DEFINE_MUTEX(m) int m
#define guard(t) (void)
#define scoped_guard(t, x) if (1)
#define EXPORT_SYMBOL_GPL(s)
/* SELECT */

struct file { void *private_data; };
struct device { int refs; };
struct controller { struct { struct device *parent; } dev; };
struct spi_device { struct controller *controller; };
struct spi_transfer {
	u8 *tx_buf, *rx_buf;
	u32 len, speed_hz;
	struct { int value, unit; } delay;
};
struct spi_message { struct spi_transfer *x; u32 actual_length; };
struct goodix {
	struct spi_device *spi;
	unsigned int clocks;
	int irq, pins, high, low;
	bool powered, initialized, enabled, wake, dead;
	struct gf_ioc_chip_info info;
};

#define __user
#define WRITE_ONCE(p, x) ((p) = (x))
#define kzalloc(n, g) calloc(1, n)
#define kfree(p) free(p)
#define SPI_DELAY_UNIT_USECS 1
#define msleep(t) assert(t == 1 || t == 15 || t == 5 || t == 60)
#define copy_from_user(dst, src, n) copy(dst, src, n)
#define copy_to_user(dst, src, n) copy(dst, src, n)
static int copy(void *d, const void *s, int n)
{
	if (!d || !s)
		return 1;
	memcpy(d, s, n);
	return 0;
}

static int pin, pin_error, pm_error, irq, wake, wake_error, calls, err_on, short_on;
static u8 id1, id2;
static int gf_port;
static int pinctrl_select_state(int p, int state)
{
	if (state == pin_error)
		return -EIO;
	pin = state;
	return 0;
}
static int pm_runtime_resume_and_get(struct device *dev)
{
	if (pm_error)
		return -EIO;
	assert(!dev->refs++);
	return 0;
}
static void pm_runtime_put(struct device *dev) { assert(!(--dev->refs)); }
static void enable_irq(int n) { assert(n == 42 && wake && !irq++); }
static void disable_irq(int n) { assert(n == 42 && !--irq); }
static int enable_irq_wake(int n)
{
	if (wake_error)
		return -EIO;
	assert(!wake++);
	return 0;
}
static int disable_irq_wake(int n) { assert(!--wake && !irq); return 0; }
static void spi_message_init_with_transfers(struct spi_message *m, struct spi_transfer *x, int n)
{
	assert(n == 1 && x->speed_hz == 1000000 && x->delay.value == 5);
	m->x = x;
}
static int spi_sync(struct spi_device *spi, struct spi_message *m)
{
	struct spi_transfer *x = m->x;

	assert(pin == 2);
	++calls;
	if (calls == 1) {
		assert(x->len == 3 && !x->rx_buf && x->tx_buf[0] == 0xf0);
		assert(!x->tx_buf[1] && !x->tx_buf[2]);
	} else {
		assert(calls == 2 && x->len == 5 && x->rx_buf && x->tx_buf[0] == 0xf1);
		x->rx_buf[1] = id1;
		x->rx_buf[2] = id2;
	}
	m->actual_length = x->len - (short_on == calls);
	return err_on == calls ? -ETIMEDOUT : 0;
}

/* MODULE */

int main(void)
{
	struct device dev = {0};
	struct controller ctl = { .dev.parent = &dev };
	struct spi_device spi = { .controller = &ctl };
	struct goodix gf = { .spi = &spi, .irq = 42, .low = 1, .high = 2 };
	struct file f = { .private_data = &gf };
	struct TEEC_UUID original = uuid_fp;
	u8 route = 0;

	assert(j10_teei_fp_uuid() == &uuid_fp);
	assert(j10_teei_goodix_detected() == -EBUSY);
	assert(!memcmp(&original, &uuid_fp, sizeof(original)));
	j10_route_used = false;
	pin_error = 2;
	assert(gf_power(&gf, true) == -EIO && !gf.powered);
	pin_error = 0;
	assert(!gf_power(&gf, true) && pin == 2);
	for (int i = 1; i <= 2; ++i) {
		calls = 0;
		err_on = i;
		assert(gf_identify(&spi) == -ETIMEDOUT && calls == i);
		calls = err_on = 0;
		short_on = i;
		assert(gf_identify(&spi) == -EIO && calls == i);
		short_on = 0;
	}
	id1 = 0x12;
	calls = 0;
	assert(gf_identify(&spi) == -ENODEV && calls == 2);
	id1 = 0;
	id2 = 0x12;
	calls = 0;
	assert(gf_identify(&spi) == -ENODEV);
	id1 = 0x12;
	calls = 0;
	assert(!gf_identify(&spi) && calls == 2);
	assert(!j10_teei_goodix_detected());
	assert(!memcmp(j10_teei_fp_uuid(), &stock_goodix, sizeof(stock_goodix)));
	assert(!j10_teei_goodix_detected());
	assert(gf_ioctl(&f, GF_IOC_INIT, 0) == -EFAULT && !gf.initialized);
	assert(gf_ioctl(&f, GF_IOC_ENABLE_IRQ, 0) == -EPIPE);
	assert(!gf_ioctl(&f, GF_IOC_INIT, (unsigned long)&route) && route == 29);
	wake_error = 1;
	assert(gf_ioctl(&f, GF_IOC_ENABLE_IRQ, 0) == -EIO && !irq);
	wake_error = 0;
	assert(!gf_ioctl(&f, GF_IOC_ENABLE_IRQ, 0) && irq);
	assert(!gf_ioctl(&f, GF_IOC_ENABLE_IRQ, 0) && irq == 1);
	assert(!gf_ioctl(&f, GF_IOC_RESET, 0) && pin == 2);
	pm_error = 1;
	assert(gf_clock(&gf, true) == -EIO && !gf.clocks);
	pm_error = 0;
	assert(!gf_clock(&gf, true) && !gf_clock(&gf, true) && dev.refs == 1);
	assert(!gf_clock(&gf, false) && dev.refs == 1);
	assert(!gf_ioctl(&f, GF_IOC_DISABLE_POWER, 0));
	assert(!dev.refs && !irq && !wake && pin == 1);
	assert(!gf_clock(&gf, false) && !gf.clocks);
	assert(!gf_ioctl(&f, GF_IOC_ENABLE_POWER, 0));
	assert(!gf_ioctl(&f, GF_IOC_ENABLE_IRQ, 0));
	assert(!gf_ioctl(&f, GF_IOC_ENABLE_SPI_CLK, 0));
	assert(!gf_ioctl(&f, GF_IOC_EXIT, 0) && !dev.refs && !irq && !wake);
	assert(gf_ioctl(&f, _IO('g', 12), 0) == -ENOTTY);
	gf.dead = true;
	assert(gf_ioctl(&f, GF_IOC_ENABLE_POWER, 0) == -ENODEV);
	puts("SPI transactions, short/error reads, G6 ID, TA selection, controls, PM/IRQ balance PASS");
}
