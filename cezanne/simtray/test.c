// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
struct gpio_desc { int dir, raw, reads; };

static int gpiod_get_direction(struct gpio_desc *d)
{
	return d->dir;
}

static int gpiod_get_raw_value_cansleep(struct gpio_desc *d)
{
	d->reads++;
	return d->raw;
}

#include "tray.h"

int main(void)
{
	u32 cells[] = { 2, 43, 0 };
	struct gpio_desc d = { .dir = 1 };

	assert(tray_wiring(cells));
	for (int i = 0; i <= 223; i++) {
		cells[1] = i;
		assert(tray_wiring(cells) == (i == 43));
	}
	cells[1] = 43;
	cells[0] = 0;
	assert(!tray_wiring(cells));
	cells[0] = 2;
	cells[2] = 1;
	assert(!tray_wiring(cells));
	for (int i = 0; i < 200; i++) {
		d.raw = i % 2;
		assert(tray_sample(&d) == d.raw);
	}
	assert(d.reads == 200);
	d.raw = -ENODEV;
	assert(tray_sample(&d) == -ENODEV);
	d.raw = 2;
	assert(tray_sample(&d) == -EIO);
	d.dir = 0;
	assert(tray_sample(&d) == -EBUSY);
	d.dir = -EIO;
	assert(tray_sample(&d) == -EIO);
	assert(d.reads == 202);
	puts("PASS J10 tray raw levels, GPIO identity, flags, direction and read failures");
}
