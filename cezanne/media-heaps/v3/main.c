// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/xattr.h>
#include <unistd.h>

enum result { OK = 0, ERROR = 1, SKIP = 2, RETRY = 75 };
enum state { DEFAULT, READ_ONLY, OWNED, READY, UNKNOWN };

static const struct {
	uid_t uid;
	gid_t gid;
	mode_t mode;
} perms[] = {
	[DEFAULT]   = {    0,    0, 0600 },
	[READ_ONLY] = {    0,    0, 0400 },
	[OWNED]     = { 1000, 1006, 0400 },
	[READY]     = { 1000, 1006, 0440 },
};

struct heap {
	const char *node, *sysdev;
	char pinned[40];
	dev_t dev;
	enum state initial, current;
};

/* O_PATH pins the inode without opening a heap for allocation. Never
 * pass the mutable /dev name to chmod/chown, including during rollback. */
static enum state inspect(const struct heap *h)
{
	static const char expected[] = "u:object_r:dmabuf_system_heap_device:s0";
	struct stat st, path;
	char label[sizeof(expected)] = { 0 };
	ssize_t n;

	if (stat(h->pinned, &st) || !S_ISCHR(st.st_mode) ||
	    st.st_rdev != h->dev || lstat(h->node, &path) ||
	    path.st_dev != st.st_dev || path.st_ino != st.st_ino)
		return UNKNOWN;
	n = getxattr(h->pinned, "security.selinux", label, sizeof(label));
	if ((n != sizeof(expected) && n != sizeof(expected) - 1) ||
	    memcmp(label, expected, sizeof(expected)))
		return UNKNOWN;
	for (int i = DEFAULT; i <= READY; i++)
		if (st.st_uid == perms[i].uid && st.st_gid == perms[i].gid &&
		    (st.st_mode & 07777) == perms[i].mode)
			return i;
	return UNKNOWN;
}

static int prepare(struct heap *h)
{
	unsigned long maj, min;
	char majstr[5], minstr[8], newline;
	int valid;
	int fd = open(h->node, O_PATH | O_NOFOLLOW | O_CLOEXEC);
	FILE *f;

	if (fd < 0)
		return errno == ENOENT ? RETRY : SKIP;
	snprintf(h->pinned, sizeof(h->pinned), "/proc/self/fd/%d", fd);
	f = fopen(h->sysdev, "r");
	if (!f)
		return errno == ENOENT ? RETRY : SKIP;
	valid = fscanf(f, "%4[0-9]:%7[0-9]%c", majstr, minstr, &newline) == 3 &&
		newline == '\n' && fgetc(f) == EOF && !ferror(f);
	fclose(f);
	if (!valid)
		return SKIP;
	maj = strtoul(majstr, NULL, 10);
	min = strtoul(minstr, NULL, 10);
	if (!maj || maj > 4095 || min > 1048575)
		return SKIP;
	h->dev = makedev(maj, min);
	h->initial = h->current = inspect(h);
	return h->initial == DEFAULT || h->initial == READY ? OK : SKIP;
}

/* Each step changes only owner or mode. The reverse order never grants
 * write access to system:camera. */
static int step(struct heap *h, enum state next)
{
	enum state seen;

	if (inspect(h) != h->current)
		return ERROR;
	if (perms[next].mode != perms[h->current].mode) {
		if (chmod(h->pinned, perms[next].mode))
			return ERROR;
	} else if (chown(h->pinned, perms[next].uid, perms[next].gid)) {
		return ERROR;
	}
	seen = inspect(h);
	if (seen != h->current)
		h->current = next;
	return seen == next ? OK : ERROR;
}

static int apply(void)
{
	struct heap heaps[] = {
		{ .node = "/dev/dma_heap/mtk_mm",
		  .sysdev = "/sys/class/dma_heap/mtk_mm/dev" },
		{ .node = "/dev/dma_heap/mtk_mm-uncached",
		  .sysdev = "/sys/class/dma_heap/mtk_mm-uncached/dev" },
	};
	for (int i = 0; i < 2; i++) {
		int rc = prepare(&heaps[i]);

		if (rc != OK)
			return rc;
	}
	if (heaps[0].dev == heaps[1].dev ||
	    major(heaps[0].dev) != major(heaps[1].dev))
		return SKIP;
	for (int i = 0; i < 2; i++) {
		while (heaps[i].current < READY) {
			if (step(&heaps[i], heaps[i].current + 1))
				goto rollback;
		}
	}
	if (inspect(&heaps[0]) == READY && inspect(&heaps[1]) == READY)
		return OK;
rollback:
	for (int i = 1; i >= 0; i--) {
		while (heaps[i].current > heaps[i].initial) {
			if (step(&heaps[i], heaps[i].current - 1)) {
				fprintf(stderr, "Rollback stopped for %s\n", heaps[i].node);
				break;
			}
		}
	}
	return ERROR;
}

int main(void)
{
	/* One-shot process. All descriptors, including the lock, close on exit. */
	int fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return ERROR;
	if (flock(fd, LOCK_EX | LOCK_NB))
		return errno == EWOULDBLOCK ? RETRY : ERROR;
	return apply();
}
