// SPDX-License-Identifier: GPL-2.0-only
/* Independent 4.14 fixtures for each J10 slot, including untouched words. */
static void check_exposure(unsigned int slot, unsigned int count,
			   int (*query)(unsigned int, struct j10_request *))
{
	static const struct j10_exposure expected[] = {
		{ 64, 4096, 50, 1, 0, 9, 2 },
		{ 64, 1024, 50, 2, 0, 4, 0 },
		{ 64, 1024, 50, 1, 1, 4, 1 },
		{ 64, 1024, 50, 2, 0, 2, 0 },
		{ 64, 1024, 50, 4, 2, 4, 0 },
	};
	const struct j10_exposure *ae = &expected[slot];
	__u64 data[4] = { UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX };
	__u32 len = 24;
	struct j10_request q = { slot, J10_BASE_GAIN, PTR(data), PTR(&len) };

	assert(!query(J10_FEATURE, &q));
	assert(data[0] == ae->min_iso && data[1] == ae->gain_step && data[2] == ae->gain_type);
	for (unsigned int i = 0; i < count; i++) {
		data[0] = i;
		len = 24;
		q.feature = J10_GAIN_RANGE;
		assert(!query(J10_FEATURE, &q));
		assert(data[0] == i && data[1] == ae->min_gain && data[2] == ae->max_gain);
		q.feature = J10_MIN_SHUTTER;
		data[2] = UINT64_MAX;
		assert(!query(J10_FEATURE, &q));
		assert(data[0] == i && data[1] == ae->min_shutter);
		assert(data[2] == (ae->exp_step ? ae->exp_step : UINT64_MAX));
		if (!ae->exp_step) {
			len = 16;
			data[1] = 0;
			assert(!query(J10_FEATURE, &q));
			assert(data[0] == i && data[1] == ae->min_shutter && data[2] == UINT64_MAX);
		}
		assert(data[3] == UINT64_MAX);
	}
#ifndef DEVICE_TEST
	for (q.feature = J10_GAIN_RANGE; q.feature <= J10_MIN_SHUTTER; q.feature++) {
		data[0] = 0;
		data[1] = data[2] = UINT64_MAX;
		for (len = 0; len <= 64; len++) {
			if (len == 24 || (len == 16 && !ae->exp_step && q.feature == J10_MIN_SHUTTER))
				continue;
			assert(query(J10_FEATURE, &q) == -EINVAL);
		}
		len = 24;
		if (q.feature != J10_BASE_GAIN) {
			data[0] = count;
			assert(query(J10_FEATURE, &q) == -EOPNOTSUPP);
			data[0] = UINT64_MAX;
			assert(query(J10_FEATURE, &q) == -EOPNOTSUPP);
		}
		assert(data[1] == UINT64_MAX && data[2] == UINT64_MAX && data[3] == UINT64_MAX);
		q.payload = 0;
		assert(query(J10_FEATURE, &q) == -EFAULT);
		q.payload = PTR(data);
	}
#endif
	printf("slot %u exposure limits verified in %u modes\n", slot, count);
}
