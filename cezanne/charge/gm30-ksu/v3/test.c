// SPDX-License-Identifier: GPL-2.0-only
/* Run the v3 binary with a real directory lock and simulated record/sysfs. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/magic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

enum { RECORD = 1001, GAUGE, COUNT };
static struct {
	const char *before, *after;
	int writes, reads, records, sleep_count, delay;
	int record_error, attr_error, write_error, count_error, wrong_fs;
	int32_t words[54];
} io;

static int fake_open(const char *path, int flags)
{
	if (!strcmp(path, ".")) {
		assert(flags == (O_RDONLY | O_DIRECTORY | O_CLOEXEC));
		return open(".", flags);
	}
	if (!strcmp(path, "/mnt/vendor/nvcfg/fg/old_fg_data")) {
		assert(flags == (O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
		io.records++;
		if (io.record_error) {
			errno = io.record_error;
			return -1;
		}
		return RECORD;
	}
	if (!strcmp(path, "/sys/class/power_supply/mtk-gauge/gm30_restore")) {
		assert(flags == (O_WRONLY | O_CLOEXEC | O_NOFOLLOW));
		if (io.attr_error) {
			errno = io.attr_error;
			return -1;
		}
		return GAUGE;
	}
	assert(!strcmp(path, "/sys/class/power_supply/battery/cycle_count"));
	assert(flags == (O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
	if (io.count_error) {
		errno = io.count_error;
		return -1;
	}
	return COUNT;
}

static int fake_close(int fd)
{
	return fd >= RECORD && fd <= COUNT ? 0 : close(fd);
}

static int fake_fstat(int fd, struct stat *st)
{
	assert(fd == RECORD);
	*st = (struct stat){ .st_uid = 1000, .st_size = sizeof(io.words),
		.st_mode = S_IFREG | 0600, .st_nlink = 1 };
	return 0;
}

static int fake_fstatfs(int fd, struct statfs *fs)
{
	assert(fd == GAUGE || fd == COUNT);
	fs->f_type = io.wrong_fs == fd ? 0 : SYSFS_MAGIC;
	return 0;
}

static ssize_t fake_pread(int fd, void *buf, size_t len, off_t offset)
{
	assert(fd == RECORD && !offset && len == sizeof(io.words));
	memcpy(buf, io.words, len);
	return len;
}

static ssize_t fake_read(int fd, void *buf, size_t len)
{
	const char *s = io.writes ? io.after : io.before;

	assert(fd == COUNT);
	io.reads++;
	if (!s || (io.writes && io.sleep_count < io.delay)) {
		errno = ENODATA;
		return -1;
	}
	assert(strlen(s) <= len);
	memcpy(buf, s, strlen(s));
	return strlen(s);
}

static ssize_t fake_write(int fd, const void *buf, size_t len)
{
	const char line[] = "362 -6137 44071\n";

	assert(fd == GAUGE && io.records == 2 && !io.writes);
	assert(len == sizeof(line) - 1 && !memcmp(buf, line, len));
	io.writes++;
	if (io.write_error) {
		errno = io.write_error;
		return -1;
	}
	return len;
}

static unsigned int fake_sleep(unsigned int seconds)
{
	assert(seconds == 1 && io.writes == 1);
	io.sleep_count++;
	return 0;
}

#define open fake_open
#define close fake_close
#define read fake_read
#define write fake_write
#define pread fake_pread
#define fstat fake_fstat
#define fstatfs fake_fstatfs
#define sleep fake_sleep
#define main run_importer
#include "main.c"
#undef main
#undef open
#undef close

static void reset(void)
{
	static const int32_t words[54] = {
		88, 764, 216, 1, [7] = 10000, 10000, 10000, 362,
		[31] = 44071, 44071, [52] = -6137,
	};
	memset(&io, 0, sizeof(io));
	io.after = "362\n";
	memcpy(io.words, words, sizeof(words));
}

static void check(int rc, int expected_writes, int seconds)
{
	assert(run_importer() == rc);
	assert(io.writes == expected_writes && io.sleep_count == seconds);
}

int main(void)
{
	const char *valid[] = { "0\n", "362\n", "512\n", "2147483647\n" };
	const char *bad[] = { "", "\n", " 0\n", "0", "1x\n", "-1\n", "1\n2\n", "2147483648\n" };
	int held = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

	assert(held >= 0 && !flock(held, LOCK_EX | LOCK_NB));
	reset();
	check(OK, 0, 0);
	assert(!io.reads && !io.records);
	close(held);
	check(OK, 1, 0);
	check(OK, 1, 0);
	assert(io.records == 2);
	for (size_t i = 0; i < sizeof(valid) / sizeof(*valid); i++) {
		reset();
		io.before = valid[i];
		check(OK, 0, 0);
		assert(!io.records);
	}
	for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
		reset();
		io.before = bad[i];
		check(ERROR, 0, 0);
		assert(!io.records);
	}
	reset(); io.count_error = ENOENT; check(RETRY, 0, 0);
	reset(); io.count_error = EACCES; check(ERROR, 0, 0);
	reset(); io.record_error = ENOENT; check(RETRY, 0, 0);
	reset(); io.record_error = EACCES; check(ERROR, 0, 0);
	reset(); io.words[31]--; check(ERROR, 0, 0);
	reset(); io.attr_error = ENOENT; check(RETRY, 0, 0);
	reset(); io.wrong_fs = COUNT; check(ERROR, 0, 0);
	reset(); io.wrong_fs = GAUGE; check(ERROR, 0, 0);
	reset(); io.write_error = EAGAIN; check(ERROR, 1, 0);
	reset(); io.write_error = ENODATA; check(ERROR, 1, 0);
	reset(); io.write_error = EALREADY; check(OK, 1, 0);
	reset(); io.write_error = EALREADY; io.after = NULL; check(ERROR, 1, 5);
	reset(); io.delay = 5; check(OK, 1, 5);
	reset(); io.delay = 6; check(ERROR, 1, 5);
	reset(); io.after = "0\n"; check(ERROR, 1, 0);
	reset(); io.after = "363\n"; check(ERROR, 1, 0);
	reset(); io.after = "junk\n"; check(ERROR, 1, 0);
	puts("PASS GM30 v3 lock contention, repeat run, late nodes, record validation, readback and errors");
	return 0;
}
