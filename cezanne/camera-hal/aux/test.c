// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/types.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define PTR(v) ((__u64)(uintptr_t)(v))
#ifndef DEVICE_TEST
#define __user
#define u64_to_user_ptr(v) ((void *)(uintptr_t)(v))
#define copy_to_user copy_user
#define copy_from_user copy_user
static int copy_user(void *to, const void *from, size_t n)
{
	if (!to || !from)
		return 1;
	memcpy(to, from, n);
	return 0;
}
#endif
#include "aux.h"
#include "../test-exposure.h"

#ifndef DEVICE_TEST
struct aux_bus {
	unsigned int slot, calls, fail, corrupt;
};

static void aux_wait(void) {}

static int aux_byte(struct aux_bus *b, unsigned int addr, unsigned int reg,
		    unsigned int len, unsigned char *value)
{
	static const unsigned char inputs[][3][4] = {
		[1] = { {0x56, 0, 2, 0x31}, {0x56, 1, 2, 0x42}, {0x54, 1, 2, 1} },
		[2] = { {0x3c, 0xfd, 1, 0}, {0x3c, 2, 1, 0}, {0x3c, 3, 1, 0x2b} },
		[3] = { {0x2d, 0, 2, 0x55}, {0x2d, 1, 2, 0x9b} },
		[4] = { {0x20, 0x16, 2, 0x13}, {0x20, 0x17, 2, 0x37} },
	};
	const unsigned char *p = inputs[b->slot][b->calls++];

	assert(addr == p[0] && len == p[2] && reg == p[1] + (b->slot == 4 ? 0x700u : 0));
	if (b->calls == b->fail)
		return -EREMOTEIO;
	*value = p[3] ^ (b->calls == b->corrupt);
	return 0;
}

static unsigned int attempts;
static int handoff_error;

static int identify(unsigned int slot)
{
	struct aux_bus b = { .slot = slot };

	attempts++;
	return handoff_error ?: read_id(&b, slot);
}

static void session_test(unsigned int slot)
{
	struct aux_session first = {}, second = {};
	struct j10_driver_info result = {};
	__u32 len = sizeof(result);
	struct j10_request q = { slot, J10_SET_DRIVER, PTR(&result), PTR(&len) };

	attempts = 0;
	assert(!aux_select(&first, slot) && attempts == 1);
	assert(!aux_query(J10_FEATURE, &q, first.measured));
	assert(aux_query(J10_FEATURE, &q, second.measured) == -ENODEV);
	handoff_error = -EHOSTDOWN;
	assert(aux_select(&first, slot) == -EHOSTDOWN && attempts == 2);
	assert(aux_query(J10_FEATURE, &q, first.measured) == -ENODEV);
	handoff_error = 0;
	assert(!aux_select(&first, slot) && attempts == 3);
	assert(!aux_select(&first, slot % 4 + 1) && attempts == 4);
	assert(aux_query(J10_FEATURE, &q, first.measured) == -ENODEV);
	assert(aux_select(&first, 5) == -ENODEV && attempts == 4 && !first.measured);
}

static void inject(unsigned int slot)
{
	struct aux_bus b = { .slot = slot };
	unsigned int n = slot < 3 ? 3 : 2;

	assert(!read_id(&b, slot) && b.calls == n);
	for (unsigned int i = 1; i <= n; ++i) {
		b = (struct aux_bus){ .slot = slot, .fail = i };
		assert(read_id(&b, slot) == -EREMOTEIO && b.calls == i);
		b = (struct aux_bus){ .slot = slot, .corrupt = i };
		assert(read_id(&b, slot) == (slot == 2 && i == 1 ? -EAGAIN : -ENODEV));
	}
}
#else
static int fd;
#endif

static int ask(unsigned int cmd, struct j10_request *q)
{
#ifdef DEVICE_TEST
	return ioctl(fd, cmd, q);
#else
	return aux_query(cmd, q, aux_table[q->index].id);
#endif
}

static int exercise(unsigned int slot)
{
	const struct aux_info *d = &aux_table[slot];
	struct j10_driver_info result = {};
	unsigned char info[296], res[108], crop[32];
	__u32 len = sizeof(result);
	struct j10_request q = { slot, J10_SET_DRIVER, PTR(&result), PTR(&len) };

#ifndef DEVICE_TEST
	inject(slot);
	session_test(slot);
	assert(aux_query(J10_FEATURE, &q, 0) == -ENODEV);
	assert(aux_query(J10_FEATURE, &q, 0x682) == -ENODEV);
	len = 47;
	assert(ask(J10_FEATURE, &q) == -EINVAL);
	len = 48;
#endif
	if (ask(J10_FEATURE, &q)) {
		fprintf(stderr, "slot %u %s: %s\n", slot, d->name, strerror(errno));
		return 1;
	}
	assert(result.id == d->id && !memcmp(result.name, d->name, sizeof(result.name)));
	assert(!result.reserved && !result.init);
	q = (struct j10_request){ slot, 0, PTR(info), PTR(res) };
	assert(!ask(J10_GETINFO2, &q));
	assert(!memcmp(info, d->info, sizeof(info)) && !memcmp(res, d->res, sizeof(res)));
	check_exposure(slot, d->count, ask);
	for (unsigned int i = 0; i < d->count; ++i) {
		const struct j10_mode *m = &d->modes[i];
		const unsigned int req[] = { J10_PERIOD, J10_PCLK, J10_MIPI, J10_FPS };
		const unsigned int vals[] = { m->period, m->pclk, m->mipi, m->fps };
		__u64 slots[3] = { i };
		for (unsigned int j = 0; j < ARRAY_SIZE(req); j++) {
			len = j == 3 ? 16 : 24;
			q = (struct j10_request){ slot, req[j], PTR(slots), PTR(&len) };
			assert(!ask(J10_FEATURE, &q));
			assert(slots[1] == vals[j] && vals[j] && !slots[2]);
		}
		q.feature = J10_CROP;
		slots[1] = PTR(crop);
		assert(!ask(J10_FEATURE, &q) && !memcmp(crop, m->crop, sizeof(crop)));
#ifndef DEVICE_TEST
		slots[0] = d->count;
		assert(ask(J10_FEATURE, &q) == -EOPNOTSUPP);
#endif
	}
	printf("slot %u %s id=%04x %u modes verified\n", slot, d->name, d->id, d->count);
	return 0;
}

#ifdef DEVICE_TEST
int main(int argc, char **argv)
{
	int ret;

	if (argc != 2 || strlen(argv[1]) != 1 || argv[1][0] < '1' || argv[1][0] > '4') {
		fprintf(stderr, "supply one pre-powered sensor slot (1..4)\n");
		return 2;
	}
	fd = open("/dev/j10-aux-camera", O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		perror("j10-aux-camera");
		return 1;
	}
	ret = exercise(argv[1][0] - '0');
	close(fd);
	return ret;
}
#else
int main(void)
{
	assert(read_id(NULL, 0) == -ENODEV && read_id(NULL, 5) == -ENODEV);
	assert(ARRAY_SIZE(routes) == ARRAY_SIZE(aux_table));
	for (unsigned int i = 1; i < ARRAY_SIZE(routes); ++i)
		assert(!exercise(i));
	puts("Host simulated ID, 20 injected faults, isolated selections and exposure calls PASS");
	return 0;
}
#endif
