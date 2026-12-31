/* SPDX-License-Identifier: GPL-2.0-only */
/* J10 voltage codes from the ON Semiconductor / Xiaomi 4.14 driver. */
#ifndef CEZANNE_FAN53870_VOLTAGE_H
#define CEZANNE_FAN53870_VOLTAGE_H

#include <linux/errno.h>

#define FAN_RAILS	7
#define FAN_STEP_UV	8000

/* FAN53870/D Rev. 11, Table 7. L1/L2 codes 1..98 are reserved.
 * The board's 3.4 V ceiling also rules out L3..L7 codes 254 and 255.
 */
static inline int fan_min_sel(unsigned int id)
{
	return id < 2 ? 99 : 16;
}

static inline int fan_max_sel(unsigned int id)
{
	return id < 2 ? 187 : 253;
}

static inline int fan_voltage(unsigned int id, int sel)
{
	static const int defaults_uv[FAN_RAILS] = {
		1048000, 1048000, 2804000, 2804000, 1804000, 2804000, 2804000,
	};

	if (id >= FAN_RAILS)
		return -EINVAL;
	if (!sel)
		return defaults_uv[id];
	if (sel < fan_min_sel(id) || sel > fan_max_sel(id))
		return -ERANGE;
	if (id < 2)
		return 800000 + (sel - 99) * FAN_STEP_UV;
	return 1500000 + (sel - 16) * FAN_STEP_UV;
}

/* Use a non-zero selector and apply the caller's upper bound after rounding. */
static inline int fan_selector(unsigned int id, int min_uv, int max_uv)
{
	int first, low, sel;

	if (id >= FAN_RAILS || min_uv < 0 || min_uv > max_uv ||
	    min_uv > fan_voltage(id, fan_max_sel(id)))
		return -EINVAL;
	first = fan_min_sel(id);
	low = fan_voltage(id, first);
	if (min_uv < low)
		min_uv = low;
	sel = first + (min_uv - low + FAN_STEP_UV - 1) / FAN_STEP_UV;
	if (sel > fan_max_sel(id) || fan_voltage(id, sel) > max_uv)
		return -EINVAL;
	return sel;
}

#endif
