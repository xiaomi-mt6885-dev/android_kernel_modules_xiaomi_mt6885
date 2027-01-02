/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_PULSE_H
#define J10_PULSE_H

/* The vendor HAL appends a 32-bit duration word. Never submit it to PWM DMA.
 * Derive time from the actual packed bits to bound waits and DMA lifetime.
 */
static inline int j10_timing(size_t bytes, u32 hz, u32 duty, u32 cycle,
			     u32 *ticks, u32 *usec)
{
	u64 denom, t, us;

	if (bytes < 8 || bytes % 4 || !cycle || !duty || duty >= cycle)
		return -EINVAL;
	if (bytes > 65536 * 4 + 4 || hz < 20000 || hz > 60000 || cycle > 65535)
		return -ERANGE;
	denom = (u64)hz * cycle;
	t = (26000000ULL * duty + denom / 2) / denom;
	if (!t || t > 65536)
		return -ERANGE;
	us = ((bytes - 4) * 8 * t + 25) / 26;
	if (us > 1000000)
		return -ERANGE;
	*ticks = t;
	*usec = us;
	return 0;
}
#endif
