// SPDX-License-Identifier: GPL-2.0-only
#include <limits.h>
#include <stdlib.h>
#include <sys/file.h>
#include "../../gm30-restore.h"

#define CYCLES "/sys/class/power_supply/battery/cycle_count"
enum result { OK = 0, ERROR = 1, RETRY = 75 };

static int read_cycles(void)
{
	struct statfs fs;
	char buf[16];
	ssize_t n;
	int value = 0, fd = open(CYCLES, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);

	if (fd < 0)
		return -errno;
	if (fstatfs(fd, &fs) || fs.f_type != SYSFS_MAGIC) {
		close(fd);
		return -ENODEV;
	}
	n = read(fd, buf, sizeof(buf));
	if (n < 0)
		value = -errno;
	close(fd);
	if (n < 0)
		return value;
	if (n < 2 || n > 11 || buf[n - 1] != '\n')
		return -EINVAL;
	for (ssize_t i = 0; i < n - 1; i++) {
		int digit = buf[i] - '0';

		if (digit < 0 || digit > 9 || value > (INT_MAX - digit) / 10)
			return -EINVAL;
		value = value * 10 + digit;
	}
	return value;
}

/* Get the expected count from a validated snapshot. The shared importer
 * independently revalidates the record immediately before its one write. */
static int saved_cycles(void)
{
	char line[48];
	int len, fd = open(GM30_RECORD, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);

	if (fd < 0)
		return -errno;
	len = gm30_read(fd, line, sizeof(line));
	close(fd);
	return len < 0 ? len : (int)strtol(line, NULL, 10);
}

static int failed(const char *stage, int rc)
{
	fprintf(stderr, "stage=%s rc=%d\n", stage, rc);
	return rc == -ENOENT || rc == -EAGAIN || rc == -EINTR ? RETRY : ERROR;
}

static int restore_once(void)
{
	const char *stage;
	int cycles = read_cycles(), saved, rc;

	if (cycles >= 0) {
		fprintf(stderr, "stage=already-valid cycles=%d\n", cycles);
		return OK;
	}
	if (cycles != -ENODATA)
		return failed("cycle-read", cycles);
	saved = saved_cycles();
	if (saved < 0)
		return failed("record-check", saved);

	rc = gm30_restore(&stage);
	if (rc && strcmp(stage, "attr-write"))
		return failed(stage, rc);
	/* An invalidated history can also return EALREADY. Require readback.
	 * After reaching write(), never ask the shell to retry the import. */
	if (rc && rc != -EALREADY) {
		fprintf(stderr, "stage=attr-write rc=%d\n", rc);
		return ERROR;
	}
	for (int i = 0; i < 6; i++) {
		if (i)
			sleep(1);
		cycles = read_cycles();
		if (cycles != -ENODATA && cycles != -EAGAIN &&
		    cycles != -EINTR && cycles != -ENOENT)
			break;
	}
	fprintf(stderr, "stage=readback write_rc=%d saved=%d observed=%d\n",
		rc, saved, cycles);
	return cycles == saved ? OK : ERROR;
}

int main(void)
{
	/* Both hooks cd to the module directory. No persistent lock or marker. */
	int rc, fd = open(".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

	if (fd < 0)
		return failed("module-dir", -errno);
	if (flock(fd, LOCK_EX | LOCK_NB)) {
		int saved = errno;

		close(fd);
		if (saved == EWOULDBLOCK) {
			fprintf(stderr, "stage=other-hook-active\n");
			return OK;
		}
		return failed("lock", -saved);
	}
	rc = restore_once();
	close(fd);
	return rc;
}
