// SPDX-License-Identifier: GPL-2.0-only
/* Run the actual J10 importer against two in-memory file descriptors. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/magic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

enum { RECORD = 21, RESTORE = 22 };
static struct {
	int fd, opens, writes, stats, reads;
	int open_error[2], stat_error[2], fail_fs;
	ssize_t bytes[2], written;
	long fs_type;
	struct stat st[2];
	int32_t words[54];
	int change;
	char line[48];
} io;

static int mock_open(const char *path, int flags)
{
	int i = io.opens++;

	assert(!io.fd && i < 2);
	if (!i) {
		assert(!strcmp(path, "/mnt/vendor/nvcfg/fg/old_fg_data"));
		assert(flags == (O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
	} else {
		assert(io.stats == 2 && io.reads == 2);
		assert(!strcmp(path, "/sys/class/power_supply/mtk-gauge/gm30_restore"));
		assert(flags == (O_WRONLY | O_CLOEXEC | O_NOFOLLOW));
	}
	if (io.open_error[i]) {
		errno = io.open_error[i];
		return -1;
	}
	io.fd = i ? RESTORE : RECORD;
	return io.fd;
}

static int mock_close(int fd)
{
	assert(io.fd && fd == io.fd);
	io.fd = 0;
	return 0;
}

static int mock_fstat(int fd, struct stat *st)
{
	int i = io.stats++;

	assert(fd == RECORD && io.fd == fd && i < 2 && io.reads == 2 * i);
	if (io.stat_error[i]) {
		errno = io.stat_error[i];
		return -1;
	}
	*st = io.st[i];
	return 0;
}

static ssize_t mock_pread(int fd, void *buf, size_t len, off_t pos)
{
	int i = io.reads++;

	assert(fd == RECORD && io.fd == fd && io.stats == 1 && i < 2);
	assert(!pos && len == sizeof(io.words));
	if (io.bytes[i] < 0) {
		errno = EIO;
		return -1;
	}
	if (i && io.change >= 0)
		io.words[io.change] ^= 1;
	memcpy(buf, io.words, io.bytes[i]);
	return io.bytes[i];
}

static int mock_fstatfs(int fd, struct statfs *fs)
{
	assert(io.fd == RESTORE && fd == io.fd);
	if (io.fail_fs) {
		errno = EIO;
		return -1;
	}
	fs->f_type = io.fs_type;
	return 0;
}

static ssize_t mock_write(int fd, const void *buf, size_t len)
{
	assert(io.fd == RESTORE && fd == io.fd && io.fs_type == SYSFS_MAGIC);
	assert(!io.fail_fs && !io.writes && len > 0 && len < sizeof(io.line));
	io.writes++;
	assert(!memchr(buf, 0, len));
	memcpy(io.line, buf, len);
	if (io.written < 0) {
		errno = -io.written;
		return -1;
	}
	return io.written < (ssize_t)len ? io.written : (ssize_t)len;
}

#define open mock_open
#define fstat mock_fstat
#define pread mock_pread
#define fstatfs mock_fstatfs
#define write mock_write
#define close mock_close
#include "gm30-restore.h"

/* Fields used by the importer from the 086a record. */
static void sample(void)
{
	static const int32_t saved[54] = {
		88, 764, 216, 1, [7] = 10000, 10000, 10000, 362,
		[31] = 44071, 44071, [52] = -6137,
	};

	memset(&io, 0, sizeof(io));
	io.st[0] = io.st[1] = (struct stat){
		.st_mode = S_IFREG | 0600, .st_uid = 1000, .st_nlink = 1,
		.st_size = sizeof(saved),
	};
	io.bytes[0] = io.bytes[1] = sizeof(saved);
	io.change = -1;
	io.fs_type = SYSFS_MAGIC;
	io.written = sizeof(io.line);
	memcpy(io.words, saved, sizeof(saved));
}

static void expect(int ret, int opens, const char *line)
{
	const char *stage = NULL;

	assert(gm30_restore(&stage) == ret);
	assert(stage && !strcmp(stage, io.open_error[0] ? "record-open" :
		opens == 1 ? "record-read" : io.open_error[1] ? "attr-open" :
		line ? "attr-write" : "attr-check"));
	assert(!io.fd && io.opens == opens && io.writes == !!line);
	if (line)
		assert(!strcmp(io.line, line));
}

static void test_record(void)
{
	static const struct { int index, value; } invalid[] = {
		{0, 0}, {1, 765}, {2, 215}, {3, 2}, {7, 8999}, {7, 10001},
		{8, 0}, {8, 10001}, {9, -1}, {9, 10001}, {10, -1},
		{32, 29999}, {32, 50001}, {52, 1},
	};
	char buf[32];
	int len;

	sample();
	expect(0, 2, "362 -6137 44071\n");
	len = gm30_format(io.words, buf, sizeof(buf));
	assert(len == (int)strlen(io.line));
	assert(gm30_format(io.words, buf, len) == -EOVERFLOW);
	assert(gm30_format(io.words, buf, len + 1) == len);
	sample();
	io.words[10] = io.words[52] = 0;
	expect(0, 2, "0 0 44071\n");
	sample();
	io.words[10] = 512;
	io.words[31] = io.words[32] = 50000;
	io.words[52] = -49999;
	expect(0, 2, "512 -49999 50000\n");
	sample();
	io.words[7] = 9000;
	io.words[8] = 1;
	io.words[10] = INT32_MAX;
	io.words[31] = 2;
	io.words[32] = 30000;
	expect(0, 2, "2147483647 -6137 27000\n");

	/* Quse truncates at each factor. The NCAR limit precedes both loads. */
	for (int i = 0; i < 3; i++) {
		sample();
		io.words[7] = 9357;
		io.words[8] = 9723;
		io.words[9] = 9503;
		io.words[31] = i == 1 ? 38102 : 38101;
		io.words[52] = i == 2 ? -41237 : -41236;
		if (!i)
			expect(0, 2, "362 -41236 41237\n");
		else
			expect(-ERANGE, 1, NULL);
	}
	for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
		sample();
		io.words[invalid[i].index] = invalid[i].value;
		expect(-EINVAL, 1, NULL);
	}
	sample();
	io.words[31] = 0;
	expect(-ERANGE, 1, NULL);
	sample();
	io.words[52] = INT32_MIN;
	expect(-ERANGE, 1, NULL);
	puts("PASS GM30 086a fields, zero and 512, aging, Quse, NCAR and bounds");
}

static void test_source(void)
{
	sample();
	io.open_error[0] = ELOOP;
	expect(-ELOOP, 1, NULL);
	for (int i = 0; i < 2; i++) {
		int invalid = i ? -EAGAIN : -EINVAL;

		sample();
		io.stat_error[i] = EIO;
		expect(i ? -EAGAIN : -EIO, 1, NULL);
		for (int delta = -1; delta <= 1; delta += 2) {
			sample();
			io.st[i].st_size += delta;
			expect(invalid, 1, NULL);
			sample();
			io.st[i].st_nlink += delta;
			expect(invalid, 1, NULL);
		}
		sample();
		io.st[i].st_uid = 0;
		expect(invalid, 1, NULL);
		sample();
		io.st[i].st_mode = S_IFIFO | 0600;
		expect(invalid, 1, NULL);
		for (int bit = S_IWOTH; bit <= S_IWGRP; bit <<= 3) {
			sample();
			io.st[i].st_mode |= bit;
			expect(invalid, 1, NULL);
		}
		for (int n = -1; n < 216; n++) {
			sample();
			io.bytes[i] = n;
			expect(-EAGAIN, 1, NULL);
		}
	}
	for (int i = 0; i < 54; i++) {
		sample();
		io.change = i;
		expect(-EAGAIN, 1, NULL);
	}
	puts("PASS GM30 record type, permissions, owner, links, size, short and unstable reads");
}

static void test_sysfs(void)
{
	const char *line = "362 -6137 44071\n";

	sample();
	io.open_error[1] = EACCES;
	expect(-EACCES, 2, NULL);
	sample();
	io.fail_fs = 1;
	expect(-ENODEV, 2, NULL);
	sample();
	io.fs_type = TMPFS_MAGIC;
	expect(-ENODEV, 2, NULL);
	sample();
	io.written = -EBUSY;
	expect(-EBUSY, 2, line);
	for (size_t n = 0; n < strlen(line); n++) {
		sample();
		io.written = n;
		expect(-EIO, 2, line);
	}
	puts("PASS GM30 sysfs path, magic, errors, short writes and descriptor cleanup");
}

int main(void)
{
	test_record();
	test_source();
	test_sysfs();
	return 0;
}
