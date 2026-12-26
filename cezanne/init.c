// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/klog.h>
#include <sys/ioctl.h>
#include <linux/fs.h>
#include <unistd.h>

#define SLOT (4 * 1024 * 1024)
#define OFFSET (8 * 1024 * 1024)
#define MAGIC "CEZANNE-ACK618-LOG1"
static unsigned char buf[SLOT];
static int logfd;
#define note(...) dprintf(logfd, "<5>cezanne: " __VA_ARGS__)

static int open_log(void)
{
	unsigned int major, minor;
	unsigned long long bytes = 0;
	char s[1024] = {0};
	int fd = open("/sys/class/block/sdc4/uevent", O_RDONLY);
	if (fd < 0)
		return -1;
	ssize_t len = read(fd, s, sizeof(s) - 1);
	close(fd);
	if (len <= 0 || !strstr(s, "\nPARTNAME=expdb\n") ||
	    sscanf(s, "MAJOR=%u\nMINOR=%u", &major, &minor) != 2)
		return -1;
	if (mknod("/dev/cezanne-log", S_IFBLK | 0600, makedev(major, minor)))
		return -1;
	fd = open("/dev/cezanne-log", O_RDWR | O_CLOEXEC);
	unlink("/dev/cezanne-log");
	if (fd < 0)
		return -1;
	if (ioctl(fd, BLKGETSIZE64, &bytes) || bytes != 40ULL * 1024 * 1024 ||
	    pread(fd, buf, SLOT, OFFSET) != SLOT)
		goto reject;
	if (memcmp(buf, MAGIC, sizeof(MAGIC) - 1))
		for (int i = 0; i < SLOT; i++)
			if (buf[i])
				goto reject;
	return fd;
reject:
	close(fd);
	return -1;
}

static void snapshot(int fd)
{
	int n = klogctl(3, (char *)buf + 4096, SLOT - 4096);
	if (n <= 0)
		return;
	memset(buf, 0, 4096);
	snprintf((char *)buf, 4096, MAGIC " %d\n", n);
	if (pwrite(fd, buf + 4096, n, OFFSET + 4096) == n) {
		if (pwrite(fd, buf, 4096, OFFSET) == 4096)
			fsync(fd);
	}
}

static int load(const char *name)
{
	char path[128];
	snprintf(path, sizeof(path), "/lib/modules/%s.ko", name);
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	int ret = fd < 0 ? -errno : syscall(SYS_finit_module, fd, "", 0);
	if (fd >= 0) {
		if (ret < 0)
			ret = -errno;
		close(fd);
	}
	note("module %s rc=%d\n", name, ret);
	return ret;
}

int main(int argc, char **argv, char **env)
{
	if (getpid() != 1)
		return 2;
	logfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	note("ACK618 stage1 begin\n");
	int mounted = mount("sysfs", "/sys", "sysfs", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL);
	load("mtk_wdt");
	if (!load("cezanne-early")) {
		load("rpmb-mtk-core");
		load("ufs-mt6885");
		load("phy-mtk-tphy");
		load("mtu3");
	}
	for (int i = 0; i < 60 && access("/sys/class/block/sdc47", F_OK); i++)
		usleep(100000);
	note("super=%d udc=%d\n", !access("/sys/class/block/sdc47", F_OK),
	     !access("/sys/class/udc/musb-hdrc", F_OK));
	for (int i = 0; i < 20 && access("/sys/class/rpmb/rpmb0/dev", F_OK); i++)
		usleep(50000);
	note("rpmb0=%d\n", !access("/sys/class/rpmb/rpmb0/dev", F_OK));
	int fd = open_log();
	if (fd >= 0)
		snapshot(fd);
	if (!access("/sys/class/block/sdc47", F_OK))
		load("isee");
	note("expdb=%d android handoff\n", fd >= 0);
	if (fd >= 0)
		snapshot(fd);
	FILE *list = fopen("/graphics.load", "r");
	if (list) {
		char name[64];
		while (fscanf(list, "%63s", name) == 1) {
			if (!strcmp(name, "mali_kbase_mt6885")) {
				char ready = 0;
				int state = open("/sys/module/cez_mfg/parameters/ready",
						 O_RDONLY | O_CLOEXEC);
				if (state >= 0) {
					if (read(state, &ready, 1) != 1)
						ready = 0;
					close(state);
				}
				if (ready != 'Y') {
					note("MFG not ready, skipping Kbase\n");
					continue;
				}
				if (fd >= 0)
					snapshot(fd);
			}
			load(name);
		}
		fclose(list);
	}
	note("drm card0=%d dsi=%d\n", !access("/sys/class/drm/card0", F_OK),
	     !access("/sys/class/drm/card0-DSI-1", F_OK));
	if (fd >= 0)
		snapshot(fd);
	if (!mounted)
		umount("/sys");
	if (fd >= 0) {
		if (!fork()) {
			for (int i = 0; i < 12; i++) {
				sleep(i < 6 ? 2 : 8);
				snapshot(fd);
			}
			_exit(0);
		}
		close(fd);
	}
	argv[0] = "/init";
	execve("/init", argv, env);
	note("exec init failed: %d\n", errno);
	for (;;)
		pause();
}
