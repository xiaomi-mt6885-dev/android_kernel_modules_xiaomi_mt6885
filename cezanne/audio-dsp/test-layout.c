// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include "j10-layout.h"

int main(void)
{
	unsigned int cases = 0;
	for (int lk = 0; lk < 2; lk++) {
		unsigned int size = lk ? 0x9c0000 : 0x1000000;
		unsigned int audio = lk ? 0x575000 : 0x5c0000;

		assert(0x440800 + audio <= size);
		assert(j10_adsp_layout(0x7a450000, size, audio) == 0);
		assert(j10_adsp_layout(0x7a450000, size, lk ? 0x5c0000 : 0x575000) == -EINVAL);
		assert(j10_adsp_layout(0x7a450000, size - 1, audio) == -EINVAL);
		assert(j10_adsp_layout(~0xffffULL, size, audio) == -ERANGE);
		for (unsigned int b = 0x3fff0000; b <= 0x80010000; b += 0x10000) {
			int ok = b >= 0x40000000 && b + size <= 0x80000000 &&
				(b >= 0x56e00000 || b + size <= 0x56000000);
			assert(j10_adsp_layout(b, size, audio) == (ok ? 0 : -ERANGE));
			assert(j10_adsp_layout(b + 1, size, audio) == -ERANGE);
			cases += 2;
		}
	}
	printf("PASS %u ADSP ranges, both layouts and crossed sizes\n", cases);
}
