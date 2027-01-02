// SPDX-License-Identifier: GPL-2.0-only
#include <stdbool.h>
#include <assert.h>
#include <stdio.h>
#include <errno.h>
#include <linux/types.h>
#include <sys/ioctl.h>
#include "travel.h"
#include <stdint.h>
#define STILL STOCK_STILL
#define SPEEDUP STOCK_SPEEDUP
#define SLOWDOWN STOCK_SLOWDOWN
#define STOP STOCK_STOP
#include "drv8846.h"
_Static_assert(sizeof(struct motor64) == sizeof(struct drv8846_private_data), "ABI layout");
_Static_assert(SET_AUTO(motor64) == MOTOR_IOC_SET_AUTO, "auto");
_Static_assert(SET_MANUAL(motor64) == MOTOR_IOC_SET_MANUAL, "manual");
_Static_assert(GET_TIME(motor64) == MOTOR_IOC_GET_REMAIN_TIME, "time");
_Static_assert(GET_STATE(motor64) == MOTOR_IOC_GET_STATE, "state");
_Static_assert(SET_AUTO(motor32) == 0x401c4468, "compat auto");
_Static_assert(GET_STATE(motor32) == 0x801c4478, "compat state");

int main(void)
{
	struct motion m = {.fast_ns = FAST_NS, .slow_ns = SLOW_NS};
	unsigned int total = 0;

	for (m.up = 0; m.up <= 1; ++m.up) {
		unsigned int limit = m.up ? 604 : 606;

		for (m.fast_ms = 0; m.fast_ms <= 607; ++m.fast_ms) {
			assert(!plan(&m, false) == (m.fast_ms && m.fast_ms <= limit));
			for (m.slow_ms = 0; m.slow_ms <= 607; ++m.slow_ms) {
				bool ok = m.fast_ms && m.slow_ms &&
					m.fast_ms + m.slow_ms <= limit;

				assert(!plan(&m, true) == ok);
				if (ok) {
					unsigned int a = pulses(m.fast_ms, true);
					unsigned int b = pulses(m.slow_ms, false);

					assert(a && b && a <= 65535 && b <= 65535);
					assert(a * FAST_NS + b * SLOW_NS <= 1000000U * limit);
				}
				total++;
			}
		}
	}
	m.fast_ms = m.slow_ms = 1;
	assert(plan(&m, true) == -EINVAL);
	m.up = 1;
	m.fast_ms = ~0U;
	assert(plan(&m, true) == -EINVAL);
	m.fast_ms = 1;
	m.slow_ms = ~0U;
	assert(plan(&m, true) == -EINVAL);
	m.slow_ms = 1;
	m.slow_ns++;
	assert(plan(&m, true) == -EINVAL);
	m.fast_ns++;
	assert(plan(&m, false) == -EINVAL);
	printf("DRV8846 travel bounds and ABI, %u pairs PASS\n", total);
}
