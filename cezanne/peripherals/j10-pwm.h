/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_PWM_H
#define J10_PWM_H
#include <linux/pwm.h>

/* Nonblocking. Zero stops and releases the hardware after the burst. */
int j10_pwm_burst(struct pwm_device *pwm, bool fast, unsigned int pulses);
int j10_pwm_ir(struct pwm_device *pwm, dma_addr_t addr, u32 words,
	       u32 ticks, u32 duration_us);
#endif
