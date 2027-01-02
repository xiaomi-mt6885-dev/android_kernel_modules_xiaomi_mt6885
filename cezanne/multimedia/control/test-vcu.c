// SPDX-License-Identifier: GPL-2.0-only
#include <stdio.h>
#include <assert.h>
#include "query.h"
_Static_assert(sizeof(struct j10_run) == 28, "A12 vpud initialization");
_Static_assert(J10_VCU_SET == 0x40587600, "A12 vpud SET");
_Static_assert(J10_VCU_GET == 0xc058760a, "A12 vpud GET");
#ifdef DEVICE_TEST
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <stdint.h>
static int fd;
static void *xfer(void *arg)
{
	struct j10_ipi msg = { .id = *(int *)arg, .len = 1, .buf = { 123, 99 } };

	assert(!ioctl(fd, J10_VCU_XFER, &msg));
	assert(msg.len == 1 && msg.buf[0] == 124 && !msg.buf[1]);
	return NULL;
}

static void *query(void *arg)
{
	struct j10_query *q = arg;

	assert(!ioctl(fd, J10_VCU_QUERY, q));
	assert(q->count == 1);
	if (q->table == J10_FORMATS)
		assert(q->formats[0].planes == 1 && q->formats[0].type == q->codec);
	else
		assert(q->sizes[0].max_w == 1920 && q->sizes[0].max_h == 1088);
	return NULL;
}

static void query_tables(void)
{
	int rw = PROT_READ | PROT_WRITE;
	void *alias = mmap(NULL, J10_DMEM_SIZE, rw, MAP_SHARED, fd, J10_DMEM_ALLOC);
	void *area = mmap((void *)0x40000000UL, J10_DMEM_SIZE, rw, MAP_SHARED, fd,
			  J10_DMEM_COMMIT);
	struct j10_query q = { 0 };

	assert(alias != MAP_FAILED && area != MAP_FAILED);
	assert((uintptr_t)area <= (1ULL << 32) - J10_DMEM_SIZE);
	assert(mmap(NULL, 4096, rw, MAP_SHARED, fd, 0) == MAP_FAILED && errno == EINVAL);
	for (q.codec = 0; q.codec <= J10_ENC; q.codec++) {
		for (q.table = 0; q.table <= J10_SIZES; q.table++) {
			struct j10_ipi msg = { .id = q.codec ? 14 : 1 };
			struct j10_query_req req;
			struct j10_query_ack ack = { 0 };
			struct j10_format fmt = { 0x34363248, q.codec, 1 };
			struct j10_framesize size = { 0x34363248, 1, 2, 32, 1920, 16, 64, 1088, 8 };
			pthread_t th;

			memset(alias, 0, J10_DMEM_SIZE);
			assert(!pthread_create(&th, NULL, query, &q));
			assert(!ioctl(fd, J10_VCU_GET, &msg) && msg.len == sizeof(req));
			memcpy(&req, msg.buf, sizeof(req));
			assert(req.op == (q.codec ? 0xc004 : 0xa006));
			assert(req.id == q.table + (q.codec ? 0 : 8));
			if (q.table)
				memcpy(alias, &size, sizeof(size));
			else
				memcpy(alias, &fmt, sizeof(fmt));
			assert(!memcmp(alias, area, sizeof(size)));
			ack.op = req.op + 0x1000;
			ack.instance = req.instance;
			ack.output = req.output;
			ack.id = req.id;
			ack.addr = (uintptr_t)area;
			msg.len = sizeof(ack);
			memcpy(msg.buf, &ack, sizeof(ack));
			assert(!ioctl(fd, J10_VCU_SET, &msg));
			assert(!pthread_join(th, NULL));
		}
	}
	assert(!munmap(area, J10_DMEM_SIZE));
	q.codec = J10_DEC;
	q.table = J10_FORMATS;
	assert(ioctl(fd, J10_VCU_QUERY, &q) == -1 && errno == ENXIO);
	assert(!munmap(alias, J10_DMEM_SIZE));
	puts("VCU test daemon mapped DMEM and answered four capability queries");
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
	query_tables();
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
