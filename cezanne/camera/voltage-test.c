// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <limits.h>
#include <stdio.h>

#include "fan53870-voltage.h"

int main(void)
{
	static const int defaults[FAN_RAILS] = {
		1048000, 1048000, 2804000, 2804000, 1804000, 2804000, 2804000,
	};
	int id, s, valid = 0;

	for (id = 0; id < FAN_RAILS; id++) {
		int floor = id < 2 ? 800000 : 1500000;
		int ceiling = id < 2 ? 1504000 : 3400000;

		assert(fan_voltage(id, 0) == defaults[id]);
		for (s = 1; s < 256; s++) {
			int uv = (id < 2 ? 8000 : 1372000) + s * 8000;

			if (uv < floor || uv > ceiling) {
				assert(fan_voltage(id, s) == -ERANGE);
				continue;
			}
			assert(fan_voltage(id, s) == uv);
			assert(fan_selector(id, uv, uv) == s);
			assert(fan_selector(id, uv - 7999, uv) == s);
			assert(fan_selector(id, uv - 1, uv - 1) == -EINVAL);
			assert(fan_selector(id, uv + 1, uv + 7999) == -EINVAL);
			valid++;
		}
		assert(fan_selector(id, floor - 1, floor - 1) == -EINVAL);
		assert(fan_selector(id, ceiling + 1, INT_MAX) == -EINVAL);
		assert(fan_selector(id, INT_MAX, INT_MAX) == -EINVAL);
		assert(fan_selector(id, 1, 0) == -EINVAL);
		assert(fan_selector(id, -1, INT_MAX) == -EINVAL);
	}
	assert(fan_selector(FAN_RAILS, 1, INT_MAX) == -EINVAL);
	assert(fan_selector(0, 1100000, 1100000) == -EINVAL);
	assert(fan_selector(0, 1100000, 1104000) == 137);
	assert(fan_selector(0, 1150000, 1504000) == 143);
	assert(fan_selector(1, 1200000, 1200000) == 149);
	assert(fan_selector(4, 1800000, 1800000) == -EINVAL);
	assert(fan_selector(4, 1800000, 1804000) == 54);
	assert(fan_selector(2, 2800000, 2800000) == -EINVAL);
	assert(fan_selector(2, 2800000, 2804000) == 179);
	assert(fan_selector(2, 2900000, 2900000) == 191);
	assert(fan_selector(2, 3400000, 3400000) == -EINVAL);
	printf("FAN53870: 7 x 256 register values, %d legal nonzero selectors, bounds OK\n",
	       valid);
	return 0;
}
