/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_TRAY_H
#define J10_TRAY_H

static inline int tray_wiring(const u32 cells[3])
{
	return cells[0] && cells[1] == 43 && !cells[2];
}

static inline int tray_sample(struct gpio_desc *desc)
{
	int direction = gpiod_get_direction(desc);
	int raw;

	if (direction < 0)
		return direction;
	if (direction != 1)
		return -EBUSY;
	raw = gpiod_get_raw_value_cansleep(desc);
	return raw > 1 ? -EIO : raw;
}

#endif
