// SPDX-License-Identifier: GPL-2.0-only
/* Host tests share the query dispatcher. The AArch64 binary submits only
 * known, read-only descriptor requests through the real device node.
 */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/types.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define PTR(p) ((__u64)(uintptr_t)(p))
#define IMX682_ID 0x0682

#ifndef DEVICE_TEST
static int copy_user(void *dst, const void *src, size_t n)
{
	if (!dst || !src)
		return 1;
	memcpy(dst, src, n);
	return 0;
}
#define __user
#define copy_to_user copy_user
#define copy_from_user copy_user
#define u64_to_user_ptr(v) ((void *)(uintptr_t)(v))
#else
static int fd;
#endif
#include "j10-query.h"
#include "test-exposure.h"

static int query_exposure(unsigned int cmd, struct j10_request *q)
{
#ifdef DEVICE_TEST
	return ioctl(fd, cmd, q);
#else
	return j10_query(cmd, q, IMX682_ID);
#endif
}

static void request(unsigned int cmd, struct j10_request *q)
{
#ifdef DEVICE_TEST
	if (ioctl(fd, cmd, q) < 0) {
		perror("kd_camera_hw ioctl");
		fprintf(stderr, "cmd=%#x feature=%u\n", cmd, q->feature);
		_exit(1);
	}
#else
	assert(j10_query(cmd, q, IMX682_ID) == 0);
#endif
}

#ifndef DEVICE_TEST
static void negative(void)
{
	__u32 len = 48;
	struct j10_driver_info buf = {};
	struct j10_request q = { 0, J10_SET_DRIVER, PTR(&buf), PTR(&len) };
	__u64 slots[3] = {};

	assert(j10_query(J10_FEATURE, &q, 0) == -ENODEV);
	assert(j10_query(J10_FEATURE, &q, 0x681) == -ENODEV);
	assert(j10_query(J10_FEATURE, NULL, IMX682_ID) == -EFAULT);
	assert(j10_query(0xc010690f, &q, IMX682_ID) == -ENOTTY);
	assert(j10_query(0xc0186914, &q, IMX682_ID) == -ENOTTY);
	q.index = 1;
	assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -ENODEV);
	assert(j10_query(J10_GETINFO2, &q, IMX682_ID) == -ENODEV);
	q.index = 0;
	for (len = 0; len <= 64; ++len)
		if (len != 48)
			assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EINVAL);
	assert(!buf.id);
	q.feature = 3105;
	assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EOPNOTSUPP);
	q.feature = 3124;
	assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EOPNOTSUPP);
	q.feature = J10_CROP;
	q.payload = PTR(slots);
	len = 16;
	assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EFAULT);
	q.feature = J10_PCLK;
	slots[0] = 9;
	assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EOPNOTSUPP);
	slots[0] = UINT64_MAX;
	assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EOPNOTSUPP);
	assert(!slots[1]);
	q.aux = 0;
	assert(j10_query(J10_FEATURE, &q, IMX682_ID) == -EFAULT);
	assert(j10_query(J10_GETINFO2, &q, IMX682_ID) == -EFAULT);
}
#endif

int main(void)
{
	struct j10_driver_info buf;
	unsigned char info[296], crop[32];
	__u16 res[54] = {};
	__u32 len = sizeof(buf);
	struct j10_request q = { 0, J10_SET_DRIVER, PTR(&buf), PTR(&len) };
	const __u32 queries[] = { J10_PERIOD, J10_PCLK, J10_MIPI, J10_FPS };

	assert(J10_FEATURE == 0xc018690f && J10_GETINFO2 == 0xc0186941 && len == 48);
#ifdef DEVICE_TEST
#ifdef J10_IDLE
	fd = open("/dev/j10-kd-camera", O_RDONLY | O_CLOEXEC);
#else
	fd = open("/dev/kd_camera_hw", O_RDONLY | O_CLOEXEC);
#endif
	if (fd < 0) {
		perror("open kd_camera_hw");
		return 1;
	}
#else
	negative();
#endif
	memset(&buf, 0xaa, sizeof(buf));
	request(J10_FEATURE, &q);
	assert(buf.id == 0x0682 && !buf.reserved && !buf.init);
	assert(!memcmp(buf.name, "imx682sunny_mipi_raw", sizeof("imx682sunny_mipi_raw")));
	q = (struct j10_request){ 0, 0, PTR(info), PTR(res) };
	request(J10_GETINFO2, &q);
	assert(!memcmp(info, j10_info, sizeof(info)) && !memcmp(res, j10_resolution, sizeof(res)));
	check_exposure(0, ARRAY_SIZE(j10_modes), query_exposure);
	assert(info[J10_CLOCK_OFFSET] == 24 && info[J10_MODES_OFFSET] == 9);
	assert(res[0] == 4624 && res[1] == 3472 && res[16] == 9248 && res[17] == 6944);
	for (unsigned int i = 0; i < ARRAY_SIZE(j10_modes); ++i) {
		const struct j10_mode *m = &j10_modes[i];
		const __u32 expected[] = { m->period, m->pclk, m->mipi, m->fps };
		__u64 slots[3] = { i, 0, 0 };

		for (unsigned int n = 0; n < ARRAY_SIZE(queries); ++n) {
			slots[1] = 0;
			len = queries[n] == J10_FPS ? 16 : 24;
			q = (struct j10_request){ 0, queries[n], PTR(slots), PTR(&len) };
			request(J10_FEATURE, &q);
			assert(slots[0] == i && slots[1] == expected[n] && !slots[2]);
		}
		memset(crop, 0xcc, sizeof(crop));
		slots[1] = PTR(crop);
		len = 16;
		q.feature = J10_CROP;
		request(J10_FEATURE, &q);
		assert(!memcmp(crop, m->crop, sizeof(crop)) && slots[1] == PTR(crop));
	}
#ifdef DEVICE_TEST
	assert(!close(fd));
	printf("device");
#else
	printf("host");
#endif
	printf(" query test passed, id=%04x name=%s modes=9 mclk=24 preview=%ux%u custom4=%ux%u\n",
	       buf.id, buf.name, res[0], res[1], res[16], res[17]);
	return 0;
}
