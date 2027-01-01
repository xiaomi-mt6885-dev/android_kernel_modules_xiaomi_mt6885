// SPDX-License-Identifier: GPL-2.0-only
/* One-way import for J10. The vendor record always stays read-only. */
#ifndef CEZANNE_GM30_RESTORE_H
#define CEZANNE_GM30_RESTORE_H

#include <errno.h>
#include <fcntl.h>
#include <linux/magic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

#define GM30_RECORD "/mnt/vendor/nvcfg/fg/old_fg_data"
#define GM30_RESTORE "/sys/class/power_supply/mtk-gauge/gm30_restore"

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error The J10 GM30 record contains little-endian 32-bit words
#endif

/* J10 GM30 uses aging_sel=0. The cycle threshold precedes application
 * of the two load factors. Accept only records whose saved Quse agrees.
 */
static int gm30_format(const int32_t *w, char *line, size_t size)
{
	int af = w[7], lf1 = w[8], lf2 = w[9], cycles = w[10];
	int quse = w[31], qmax = w[32], ncar = w[52];
	int threshold, len;
	int64_t q;

	if (w[0] != 88 || w[1] != 764 || w[2] != 216 || w[3] != 1 ||
	    af < 9000 || af > 10000 || lf1 <= 0 || lf1 > 10000 ||
	    lf2 <= 0 || lf2 > 10000 || cycles < 0 || ncar > 0 ||
	    qmax < 30000 || qmax > 50000)
		return -EINVAL;
	threshold = (int64_t)qmax * af / 10000;
	q = (int64_t)threshold * lf1 / 10000;
	if (quse <= 0 || q * lf2 / 10000 != quse || ncar <= -threshold)
		return -ERANGE;

	len = snprintf(line, size, "%d %d %d\n", cycles, ncar, threshold);
	return len > 0 && (size_t)len < size ? len : -EOVERFLOW;
}

static int gm30_valid_file(const struct stat *st)
{
	return S_ISREG(st->st_mode) && st->st_uid == 1000 && st->st_nlink == 1 &&
		!(st->st_mode & (S_IWGRP | S_IWOTH)) && st->st_size == 216;
}

static int gm30_read(int fd, char *line, size_t size)
{
	int32_t first[54], second[54];
	struct stat st;

	if (fstat(fd, &st))
		return -errno;
	if (!gm30_valid_file(&st))
		return -EINVAL;
	if (pread(fd, first, sizeof(first), 0) != sizeof(first) ||
	    pread(fd, second, sizeof(second), 0) != sizeof(second) ||
	    memcmp(first, second, sizeof(first)))
		return -EAGAIN;
	if (fstat(fd, &st) || !gm30_valid_file(&st))
		return -EAGAIN;
	return gm30_format(first, line, size);
}

static int gm30_restore(const char **stage)
{
	struct statfs fs;
	char line[48];
	int fd, len, ret;
	ssize_t n;

	*stage = "record-open";
	fd = open(GM30_RECORD, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
	if (fd < 0)
		return -errno;
	*stage = "record-read";
	len = gm30_read(fd, line, sizeof(line));
	close(fd);
	if (len < 0)
		return len;

	*stage = "attr-open";
	fd = open(GM30_RESTORE, O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
	if (fd < 0)
		return -errno;
	*stage = "attr-check";
	ret = -ENODEV;
	if (!fstatfs(fd, &fs) && fs.f_type == SYSFS_MAGIC) {
		*stage = "attr-write";
		n = write(fd, line, len);
		ret = n < 0 ? -errno : n == len ? 0 : -EIO;
	}
	close(fd);
	return ret;
}

#endif
