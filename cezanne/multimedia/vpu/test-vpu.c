// SPDX-License-Identifier: GPL-2.0-only
#include <stdio.h>
#include <assert.h>
#include "vpu.h"
_Static_assert(sizeof(struct j10_header) == 100, "LK header");
_Static_assert(sizeof(struct j10_pre) == 64, "preload");
_Static_assert(sizeof(struct j10_algo) == 44, "algorithm");
#ifdef DEVICE_TEST
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
int main(int argc, char **argv)
{
	struct j10_layout l;
	struct j10_image img[VPU_IMAGES];
	int fd;

	if (argc > 2 || (argc == 2 && strcmp(argv[1], "--index"))) {
		fprintf(stderr, "usage: %s [--index]\n", argv[0]);
		return 2;
	}
	fd = open("/dev/j10-vpu-dir", O_RDONLY);
	if (fd < 0 || ioctl(fd, J10_VPU_LAYOUT, &l)) {
		perror("VPU LK layout");
		return 1;
	}
	printf("Validated LK reservation %u KiB, directory %u KiB\n",
		l.size / 1024, (l.pre - l.head) / 1024);
	if (argc == 2) {
		if (ioctl(fd, J10_VPU_INDEX, img)) {
			perror("VPU directory");
			return 1;
		}
		for (unsigned i = 0; i < VPU_IMAGES; i++) {
			const struct j10_image *im = img + i;

			printf("image %u version %08x date %08x algorithms %u/%u/%u pre-segments %u/%u/%u\n",
				i, im->version, im->build_date,
				im->algorithms[0], im->algorithms[1], im->algorithms[2],
				im->pre_segments[0], im->pre_segments[1], im->pre_segments[2]);
		}
	}
	close(fd);
	return 0;
}
#else
#include <stdlib.h>
int main(void)
{
	struct j10_layout l;
	struct j10_image out[VPU_IMAGES];
	struct {
		struct j10_header h;
		struct j10_algo a;
		struct j10_pre p;
	} fixture = {
		.h = { .version = 1, .bytes = sizeof(fixture), .algorithms = 1,
		       .algo_off = 100, .preloads = 1, .pre_off = 144 },
		.a = { .cores = 3, .length = 4096, .name = "test" },
		.p = { .cores = 4, .filesz = 256 },
	};
	assert(fread(&l, sizeof(l), 1, stdin) == 1);
	assert(!j10_layout_check(&l));
	__u32 bytes = l.pre - l.head;
	unsigned char *dir = calloc(1, bytes);
	assert(dir && bytes >= VPU_IMAGES * sizeof(fixture));
	fixture.a.offset = l.algo[2];
	fixture.p.offset = l.pre;
	for (unsigned i = 0; i < VPU_IMAGES; i++)
		memcpy(dir + i * sizeof(fixture), &fixture, sizeof(fixture));
	assert(!j10_index(&l, dir, bytes, out));
	for (unsigned i = 0; i < VPU_IMAGES; i++) {
		assert(out[i].version == 1 && out[i].algorithms[0] == 1 &&
		       out[i].algorithms[1] == 1 && !out[i].algorithms[2]);
		assert(out[i].pre_segments[2] == 1 && !out[i].pre_segments[0]);
	}
	for (__u32 i = 0; i < bytes; i++)
		assert(j10_index(&l, dir, i, out) == -EINVAL);
#define BAD(field, value) do { \
	__typeof__(fixture.field) saved = fixture.field; \
	fixture.field = (value); \
	memcpy(dir + 2 * sizeof(fixture), &fixture, sizeof(fixture)); \
	assert(j10_index(&l, dir, bytes, out) == -EBADMSG); \
	fixture.field = saved; \
} while (0)
	BAD(h.bytes, 0);
	BAD(h.bytes, bytes);
	BAD(h.algorithms, ~0U);
	BAD(h.preloads, ~0U);
	BAD(h.segments, ~0U);
	BAD(h.algo_off, ~0U);
	BAD(h.pre_off, 0);
	BAD(a.offset, l.algo[2] - 1);
	BAD(a.length, ~0U);
	BAD(p.offset, l.pre - 1);
	BAD(p.filesz, ~0U);
	free(dir);
	l.iram[1][2] = l.iram[0][2];
	assert(j10_layout_check(&l) == -EINVAL);
	printf("VPU LK layout + synthetic 3 image index, %u truncations and 12 corrupt cases passed\n", bytes);
}
#endif
