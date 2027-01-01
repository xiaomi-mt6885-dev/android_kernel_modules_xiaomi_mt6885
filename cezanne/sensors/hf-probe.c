// SPDX-License-Identifier: GPL-2.0-only
/* A bounded userspace event test for the J10 4.14 HF manager ABI. */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define __packed __attribute__((packed))
#define __aligned(x) __attribute__((aligned(x)))
#include "hf_sensor_io.h"
#include "hf_sensor_type.h"

struct sensor_info {
	uint8_t sensor_type;
	uint32_t gain;
	char name[16];
	char vendor[16];
};

_Static_assert(sizeof(struct hf_manager_cmd) == 52, "cmd");
_Static_assert(sizeof(struct hf_manager_event) == 76, "event");
_Static_assert(sizeof(struct ioctl_packet) == 68, "ioctl");
_Static_assert(sizeof(struct sensor_info) == 40, "sensor_info");

static int enumerate(int fd, int target)
{
	struct ioctl_packet ready = {0};
	bool found = false;
	int n = 0;

	if (ioctl(fd, HF_MANAGER_REQUEST_READY_STATUS, &ready))
		return -1;
	printf("ready=%d\n", ready.status);
	for (int i = 1; i < SENSOR_TYPE_SENSOR_MAX; i++) {
		struct ioctl_packet p = {.sensor_type = i};
		struct sensor_info info;

		if (ioctl(fd, HF_MANAGER_REQUEST_REGISTER_STATUS, &p))
			return -1;
		if (!p.status)
			continue;
		if (ioctl(fd, HF_MANAGER_REQUEST_SENSOR_INFO, &p))
			return -1;
		memcpy(&info, p.byte, sizeof(info));
		if (info.sensor_type != i || !info.gain || !info.name[0]) {
			errno = EPROTO;
			return -1;
		}
		printf("type=%d name=%.16s vendor=%.16s gain=%u\n",
		       i, info.name, info.vendor, info.gain);
		if (i == target)
			found = true;
		n++;
	}
	printf("registered=%d\n", n);
	if (!n || !ready.status || (target && !found)) {
		errno = ENODEV;
		return -1;
	}
	return 0;
}

static bool vector(int type)
{
	return type == SENSOR_TYPE_ACCELEROMETER || type == SENSOR_TYPE_GYROSCOPE ||
	       type == SENSOR_TYPE_MAGNETIC_FIELD;
}

static int command(int fd, int type, int action)
{
	struct hf_manager_cmd c = {
		.sensor_type = type,
		.action = action,
		.delay = vector(type) ? 20000000 : 100000000,
	};
	ssize_t rc = write(fd, &c, sizeof(c));

	/* 4.14 returns the device's status directly. Zero means success. */
	if (rc > 0)
		errno = EPROTO;
	return rc ? -1 : 0;
}

static int64_t now_ms(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts))
		return -1;
	return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int sample(int fd, int type)
{
	struct pollfd p = {.fd = fd, .events = POLLIN};
	struct hf_manager_event events[16];
	const int needed = vector(type) ? 16 : 1;
	int64_t first = 0, last = 0, start = now_ms();
	int64_t flush_at = start + 2000, end = start + 3000;
	int n = 0, changed = 0;
	int32_t prev[3] = {0};
	bool sent = false, flushed = false;

	if (start < 0)
		return -1;

	for (;;) {
		int64_t now = now_ms();
		ssize_t bytes;
		int rc;

		if (now < 0)
			return -1;
		if (now >= end)
			break;
		/* Reserve the last second for a flush even on a silent channel. */
		if (!sent && (n >= needed || now >= flush_at)) {
			if (command(fd, type, HF_MANAGER_SENSOR_FLUSH)) {
				int err = errno;

				fprintf(stderr, "type=%d data=%d flush_sent=0 errno=%d\n",
					type, n, err);
				errno = err;
				return -1;
			}
			sent = true;
			continue;
		}
		rc = poll(&p, 1, (sent ? end : flush_at) - now);
		if (rc < 0 && errno == EINTR)
			continue;
		if (rc < 0)
			return -1;
		if (!rc)
			continue;
		if (!(p.revents & POLLIN)) {
			errno = EIO;
			return -1;
		}
		bytes = read(fd, events, sizeof(events));
		if (bytes < 0)
			return -1;
		if (!bytes || bytes % sizeof(*events)) {
			errno = EPROTO;
			return -1;
		}
		for (size_t i = 0; i < (size_t)bytes / sizeof(*events); i++) {
			struct hf_manager_event *e = &events[i];

			if (e->sensor_type != type)
				continue;
			if (sent && e->action == FLUSH_ACTION) {
				flushed = true;
				continue;
			}
			if (e->action != DATA_ACTION)
				continue;
			if (e->timestamp <= last) {
				errno = ERANGE;
				return -1;
			}
			if (!n)
				first = e->timestamp;
			if (n && memcmp(prev, e->word, sizeof(prev)))
				changed++;
			last = e->timestamp;
			memcpy(prev, e->word, sizeof(prev));
			if (++n <= 3 && !vector(type))
				printf("t_ns=%" PRId64 " value=%d aux=%d\n", last, prev[0], prev[1]);
			else if (n <= 3)
				printf("t_ns=%" PRId64 " xyz=%d/%d/%d accuracy=%u\n",
				       last, prev[0], prev[1], prev[2], e->accurancy);
		}
		if (flushed && n >= needed) {
			printf("type=%d data=%d changes=%d span_ns=%" PRId64 " flush=1\n",
			       type, n, changed, last - first);
			if (!vector(type) || changed)
				return 0;
			errno = ENODATA;
			return -1;
		}
	}
	fprintf(stderr, "timeout type=%d data=%d changes=%d flush_sent=%d flush=%d\n",
		type, n, changed, sent, flushed);
	errno = ETIMEDOUT;
	return -1;
}

int main(int argc, char **argv)
{
	int fd, rc = 1, type = 0;

	if (argc == 2 && !strcmp(argv[1], "accel"))
		type = SENSOR_TYPE_ACCELEROMETER;
	else if (argc == 2 && !strcmp(argv[1], "gyro"))
		type = SENSOR_TYPE_GYROSCOPE;
	else if (argc == 2 && !strcmp(argv[1], "mag"))
		type = SENSOR_TYPE_MAGNETIC_FIELD;
	else if (argc == 2 && !strcmp(argv[1], "light"))
		type = SENSOR_TYPE_LIGHT;
	else if (argc == 2 && !strcmp(argv[1], "luxb"))
		type = SENSOR_TYPE_LUX_B;
	else if (argc == 2 && !strcmp(argv[1], "prox"))
		type = SENSOR_TYPE_PROXIMITY;
	else if (argc != 1) {
		fprintf(stderr, "usage: %s [accel|gyro|mag|light|luxb|prox]\n", argv[0]);
		return 2;
	}
	setbuf(stdout, NULL);
	fd = open("/dev/hf_manager", (type ? O_RDWR : O_RDONLY) | O_CLOEXEC);
	if (fd < 0) {
		perror("open hf_manager");
		return 1;
	}
	if (enumerate(fd, type)) {
		perror("enumerate");
	} else if (!type) {
		rc = 0;
	} else if (command(fd, type, HF_MANAGER_SENSOR_ENABLE)) {
		perror("enable");
	} else {
		rc = sample(fd, type) != 0;
		if (rc)
			perror("sample");
		if (command(fd, type, HF_MANAGER_SENSOR_DISABLE)) {
			perror("disable");
			rc = 1;
		} else {
			puts("disabled=1");
		}
	}
	if (close(fd)) {
		perror("close");
		return 1;
	}
	return rc;
}
