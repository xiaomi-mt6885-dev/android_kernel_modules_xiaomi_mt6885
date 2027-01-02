// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
typedef uint64_t u64;
#include "j10-pulse.h"

int main(void)
{
	u32 t, us, hz, d, c, n = 0;

	assert(j10_timing(0, 38009, 1, 3, &t, &us) == -EINVAL);
	assert(j10_timing(4, 38009, 1, 3, &t, &us) == -EINVAL);
	assert(j10_timing(9, 38009, 1, 3, &t, &us) == -EINVAL);
	assert(j10_timing(8, 38009, 0, 3, &t, &us) == -EINVAL);
	assert(j10_timing(8, 38009, 1, 0, &t, &us) == -EINVAL);
	assert(j10_timing(8, 38009, 3, 3, &t, &us) == -EINVAL);
	assert(j10_timing(8, 38009, 4, 3, &t, &us) == -EINVAL);
	assert(j10_timing(8, 38009, 1, 65536, &t, &us) == -ERANGE);
	assert(j10_timing(8, 19999, 1, 3, &t, &us) == -ERANGE);
	assert(j10_timing(8, 60001, 1, 3, &t, &us) == -ERANGE);
	assert(j10_timing(8, 60000, 1, 65535, &t, &us) == -ERANGE);
	assert(j10_timing(8, 38009, 1, 3, &t, &us) == 0);
	assert(t == 228 && us == 281);
	assert(j10_timing(14256, 38009, 1, 3, &t, &us) == 0);
	assert(us <= 1000000);
	assert(j10_timing(14260, 38009, 1, 3, &t, &us) == -ERANGE);
	assert(j10_timing(65536*4+4, 26000, 1, 1000, &t, &us) == 0);
	assert(t == 1);
	assert(j10_timing(65536*4+8, 26000, 1, 1000, &t, &us) == -ERANGE);
	assert(j10_timing(SIZE_MAX - 3, 26000, 1, 1000, &t, &us) == -ERANGE);
	for (hz = 20000; hz <= 60000; hz += 100)
		for (c = 2; c <= 16; c++)
			for (d = 1; d < c; d++) {
				u32 words;

				assert(!j10_timing(8, hz, d, c, &t, &us));
				words = 26000000 / (32*t);
				assert(!j10_timing(words*4+4, hz, d, c, &t, &us));
				assert(us*26 >= words*32*t);
				assert((us-1)*26 < words*32*t);
				assert(j10_timing(words*4+8, hz, d, c, &t, &us) == -ERANGE);
				n++;
			}
	printf("IR timing passed: %u carrier/duty combinations\n", n);
	return 0;
}
