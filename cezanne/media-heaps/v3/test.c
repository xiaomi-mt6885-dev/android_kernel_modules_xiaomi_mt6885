// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/xattr.h>
#include <unistd.h>

/* Fake only filesystem calls. The production parser and transitions run as-is. */
static struct stat st[2];
static char sysdev[2][32];
static int missing, no_sys, bad_label, busy, replaced;
static int writes, fail_at, noop_at, replace_at, relabel_at, touched[2];

static int which(const char *path, const char *a, const char *b)
{
	assert(!strcmp(path, a) || !strcmp(path, b));
	return strcmp(path, a) != 0;
}

static int node(const char *path)
{
	return which(path, "/dev/dma_heap/mtk_mm", "/dev/dma_heap/mtk_mm-uncached");
}

static int pinned(const char *path)
{
	return which(path, "/proc/self/fd/6", "/proc/self/fd/7");
}

static int fake_open(const char *path, int flags)
{
	if (!strcmp(path, "/proc/self/exe"))
		return 5;
	assert(flags == (O_PATH | O_NOFOLLOW | O_CLOEXEC));
	int i = node(path);
	if (missing == i) {
		errno = ENOENT;
		return -1;
	}
	return i + 6;
}

static int fake_lock(int fd, int op)
{
	assert(fd == 5 && op == (LOCK_EX | LOCK_NB));
	errno = EWOULDBLOCK;
	return busy ? -1 : 0;
}

static FILE *fake_sys(const char *path)
{
	int i = which(path, "/sys/class/dma_heap/mtk_mm/dev",
		      "/sys/class/dma_heap/mtk_mm-uncached/dev");
	if (no_sys == i) {
		errno = ENOENT;
		return NULL;
	}
	return fmemopen(sysdev[i], strlen(sysdev[i]), "r");
}

static int fake_stat(int i, struct stat *s, int is_path)
{
	*s = st[i];
	if (is_path && replaced == i)
		s->st_ino++;
	return 0;
}

static ssize_t fake_label(const char *path, const char *attr, char *dst, size_t len)
{
	static const char label[] = "u:object_r:dmabuf_system_heap_device:s0";
	int i = pinned(path);
	assert(!strcmp(attr, "security.selinux") && len == sizeof(label));
	memcpy(dst, label, len);
	if (bad_label == i)
		dst[0] = 'x';
	return len - i;
}

static int mutate(int i, int mode, int uid, int gid)
{
	assert(replaced != i && bad_label != i && S_ISCHR(st[i].st_mode));
	writes++;
	touched[i]++;
	if (writes == fail_at)
		return -1;
	if (writes == noop_at)
		return 0;
	if (mode) {
		assert(mode == 0400 || mode == 0440 || mode == 0600);
		st[i].st_mode = S_IFCHR | mode;
	} else {
		assert((st[i].st_mode & 07777) == 0400);
		st[i].st_uid = uid;
		st[i].st_gid = gid;
	}
	if (writes == replace_at)
		replaced = i;
	if (writes == relabel_at)
		bad_label = i;
	return 0;
}

#define open fake_open
#define flock fake_lock
#define fopen(path, mode) fake_sys(path)
#define stat(path, s) fake_stat(pinned(path), s, 0)
#define lstat(path, s) fake_stat(node(path), s, 1)
#define getxattr fake_label
#define chmod(path, mode) mutate(pinned(path), mode, 0, 0)
#define chown(path, uid, gid) mutate(pinned(path), 0, uid, gid)
#define main run
#include "main.c"
#undef main

static void reset(int ready_mask)
{
	missing = no_sys = bad_label = replaced = -1;
	writes = fail_at = noop_at = replace_at = relabel_at = busy = 0;
	for (int i = 0; i < 2; i++) {
		int s = (ready_mask & (1 << i)) ? READY : DEFAULT;
		touched[i] = 0;
		st[i] = (struct stat) {
			.st_ino = i + 10, .st_rdev = makedev(247, i + 2),
			.st_mode = S_IFCHR | perms[s].mode,
			.st_uid = perms[s].uid, .st_gid = perms[s].gid,
		};
		snprintf(sysdev[i], sizeof(sysdev[i]), "247:%d\n", i + 2);
	}
}

static void expect(int ready_mask)
{
	for (int i = 0; i < 2; i++) {
		int s = (ready_mask & (1 << i)) ? READY : DEFAULT;
		assert(st[i].st_uid == perms[s].uid && st[i].st_gid == perms[s].gid);
		assert(st[i].st_mode == (S_IFCHR | perms[s].mode));
	}
}

int main(void)
{
	for (int mask = 0; mask <= 3; mask++) {
		int count = mask == 0 ? 6 : (mask == 3 ? 0 : 3);
		reset(mask);
		assert(run() == OK && writes == count);
		assert(run() == OK && writes == count);
		expect(3);
		for (int i = 1; i <= count; i++) {
			for (int silent = 0; silent <= 1; silent++) {
				reset(mask);
				if (silent)
					noop_at = i;
				else
					fail_at = i;
				assert(run() == ERROR);
				expect(mask);
				for (int j = 0; j < 2; j++)
					if (mask & (1 << j))
						assert(!touched[j]);
			}
		}
	}
	for (int i = 0; i < 2; i++) {
		reset(0); missing = i;
		assert(run() == RETRY && !writes);
		missing = -1; no_sys = i;
		assert(run() == RETRY && !writes);
		no_sys = -1;
		assert(run() == OK && writes == 6);
		reset(0); bad_label = i;
		assert(run() == SKIP && !writes);
		reset(0); st[i].st_uid = 2000;
		assert(run() == SKIP && !writes);
		reset(0); st[i].st_gid = 2000;
		assert(run() == SKIP && !writes);
		reset(0); st[i].st_rdev = makedev(247, 4);
		assert(run() == SKIP && !writes);
		for (int m = 0; m < 4; m++) {
			int modes[] = { S_IFLNK | 0600, S_IFREG | 0600,
					S_IFCHR | 0400, S_IFCHR | 0660 };
			reset(0); st[i].st_mode = modes[m];
			assert(run() == SKIP && !writes);
		}
	}
	reset(0); busy = 1;
	assert(run() == RETRY && !writes);
	reset(0); strcpy(sysdev[1], "247:2\n"); st[1].st_rdev = st[0].st_rdev;
	assert(run() == SKIP && !writes);
	reset(0); strcpy(sysdev[1], "248:3\n"); st[1].st_rdev = makedev(248, 3);
	assert(run() == SKIP && !writes);
	reset(0); strcpy(sysdev[1], "247:3\njunk");
	assert(run() == SKIP && !writes);
	reset(0); strcpy(sysdev[1], "+247:3\n");
	assert(run() == SKIP && !writes);
	reset(0); strcpy(sysdev[1], "247:4294967299\n");
	assert(run() == SKIP && !writes);
	reset(0); replace_at = 4;
	assert(run() == ERROR && touched[1] == 1 && touched[0] == 6);
	reset(0); relabel_at = 5;
	assert(run() == ERROR && touched[1] == 2 && touched[0] == 6);
	puts("PASS heap identity, permissions, both mixed states, idempotence and rollback");
}
