// SPDX-License-Identifier: GPL-2.0-only
#include <stdio.h>
#include <assert.h>
#include "vcu.h"
_Static_assert(sizeof(struct j10_run) == 28, "A12 vpud initialization");
_Static_assert(J10_VCU_SET == 0x40587600, "A12 vpud SET");
_Static_assert(J10_VCU_GET == 0xc058760a, "A12 vpud GET");
#ifdef DEVICE_TEST
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/ioctl.h>
static int fd;
static void *xfer(void *arg)
{
	struct j10_ipi msg = { .id = *(int *)arg, .len = 1, .buf = { 123, 99 } };

	assert(!ioctl(fd, J10_VCU_XFER, &msg));
	assert(msg.len == 1 && msg.buf[0] == 124 && !msg.buf[1]);
	return NULL;
}

int main(void)
{
	int ids[] = { 13, 14 };
	struct j10_run caps = { 1, "transport-test", 4, 8 }, actual;
	struct j10_ipi msg = { .len = sizeof(caps) };
	pthread_t th[2];
	fd = open("/dev/j10-vcu-ipi", O_RDWR);
	if (fd < 0) {
		perror("open");
		return 1;
	}
	assert(open("/dev/j10-vcu-ipi", O_RDWR) == -1 && errno == EBUSY);
	memcpy(msg.buf, &caps, sizeof(caps));
	assert(!ioctl(fd, J10_VCU_SET, &msg));
	assert(!ioctl(fd, J10_VCU_RUN, &actual) && !memcmp(&actual, &caps, sizeof(caps)));
	for (int i = 0; i < 2; i++)
		assert(!pthread_create(&th[i], NULL, xfer, ids + i));
	for (int i = 1; i >= 0; i--) {
		msg.id = i ? 21 : 0;
		assert(!ioctl(fd, J10_VCU_GET, &msg));
		assert(msg.id == ids[i] && msg.len == 1 && msg.buf[0] == 123 && !msg.buf[1]);
		msg.buf[0]++;
		assert(!ioctl(fd, J10_VCU_SET, &msg));
		assert(ioctl(fd, J10_VCU_SET, &msg) == -1 && errno == EPROTO);
	}
	for (int i = 0; i < 2; i++)
		assert(!pthread_join(th[i], NULL));
	close(fd);
	puts("VCU IPI both lanes passed with test daemon");
	return 0;
}
#else
int main(void)
{
	int count = 0;
	for (int id = -2; id <= 50; id++) {
		for (unsigned len = 0; len < 84; len++) {
			struct j10_slot slot = { 0 };
			struct j10_ipi req = { .id = id, .len = len };

			memset(req.buf, 0xef, sizeof(req.buf));
			if (id < 1 || id > 21 || !len || len > 80) {
				assert(j10_enqueue(&slot, &req) == -EINVAL);
				continue;
			}
			assert(j10_lane(id) == (id >= 14));
			assert(!j10_enqueue(&slot, &req));
			assert(j10_enqueue(&slot, &req) == -EBUSY);
			assert(j10_reply(&slot, &req) == -EPROTO);
			for (unsigned i = 0; i < 80; i++)
				assert(slot.msg.buf[i] == (i < len ? 0xef : 0));
			slot.state = J10_FETCHED;
			req.id++;
			assert(j10_reply(&slot, &req) == -EPROTO);
			req.id--;
			req.len = ~0u;
			assert(j10_reply(&slot, &req) == -EINVAL);
			req.len = len;
			assert(!j10_reply(&slot, &req));
			assert(j10_reply(&slot, &req) == -EPROTO);
			count++;
		}
	}
	printf("VCU 4452 ID/length pairs, %d valid, bad ACK and stale bytes rejected\n", count);
}
#endif
