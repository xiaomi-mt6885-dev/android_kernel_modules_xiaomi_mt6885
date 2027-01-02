/* SPDX-License-Identifier: GPL-2.0-only */
static const __u32 features[] = {
	J10_PD_CAP, J10_VC_INFO, J10_PD_INFO, J10_AWB_REQ,
	J10_START_NS, J10_FRAME_CTRL, J10_BINNING
};

static void check_more(void)
{
	unsigned int total = 0;

	assert(sizeof(j10_pd) == 460 && sizeof(j10_vc) == 60);
	for (unsigned int i = 0; i < 9; i++) {
		unsigned int cap = i <= 5 && i != 3;

		for (unsigned int k = 0; k < ARRAY_SIZE(features); k++) {
			__u32 f = features[k];
			for (__u32 n = f == J10_FRAME_CTRL ? 24 : 16; n <= 24; n += 8) {
				unsigned char data[462], expected[462];
				__u64 slots[3] = { i, UINT64_MAX, 0xaabbccdd12345678ull };
				__u32 len = n;
				struct j10_request q = { 0, f, PTR(slots), PTR(&len) };

				memset(data, 0xa5, sizeof(data));
				memcpy(expected, data, sizeof(data));
				if (f == J10_BINNING) {
					slots[0] = UINT64_MAX;
					slots[1] = i;
				} else if (f == J10_PD_INFO || f == J10_VC_INFO) {
					int pd = f == J10_PD_INFO;
					size_t size = pd ? sizeof(j10_pd) : sizeof(j10_vc);

					slots[1] = PTR(data + 1);
					if (cap)
						memcpy(expected + 1, pd ? j10_pd : j10_vc, size);
					else
						memset(expected + 1, 0, size);
				}
				request(J10_FEATURE, &q);
				assert(!memcmp(data, expected, sizeof(data)));
				if (f == J10_BINNING) {
					assert(len == 4 && slots[1] == i);
					assert(slots[0] == (0xffffffff00000000ull |
					       ((i == 3 || i == 6) ? 2u : 1u)));
				} else {
					assert(len == n && slots[0] == i);
					if (f == J10_PD_CAP)
						assert(slots[1] == cap);
					else if (f == J10_AWB_REQ)
						assert(slots[1] == (i == 7));
					else if (f == J10_START_NS)
						assert(slots[1] == 6435000);
					else if (f == J10_FRAME_CTRL)
						assert(slots[1] == 1 && slots[2] == 48);
					else
						assert(slots[1] == PTR(data + 1));
				}
				if (f != J10_FRAME_CTRL)
					assert(slots[2] == 0xaabbccdd12345678ull);
				total++;
			}
		}
	}
	assert(total == 117);
	puts("PASS 7 IMX682 queries, 9 modes, 117 requests, VC/PDAF guards and inactive zeroes");
}

#ifndef DEVICE_TEST
static void negative_more(void)
{
	unsigned int total = 0;

	for (unsigned int k = 0; k < ARRAY_SIZE(features); k++) {
		__u32 f = features[k], len;
		__u64 slots[3] = {};
		struct j10_request q = { 0, f, PTR(slots), PTR(&len) };

		for (len = 0; len <= 64; len++) {
			if (len == 24 || (len == 16 && f != J10_FRAME_CTRL))
				continue;
			assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EINVAL);
			total++;
		}
		len = 24;
		assert(j10_query(J10_FEATURE, &q, 0) == -ENODEV);
		if (f == J10_VC_INFO || f == J10_PD_INFO)
			assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EFAULT);
		slots[f == J10_BINNING] = 9;
		assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EOPNOTSUPP);
		slots[f == J10_BINNING] = UINT64_MAX;
		assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EOPNOTSUPP);
		q.payload = 0;
		assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EFAULT);
	}
	printf("PASS %u malformed lengths, invalid modes, missing ID and null buffers\n", total);
}
#endif
