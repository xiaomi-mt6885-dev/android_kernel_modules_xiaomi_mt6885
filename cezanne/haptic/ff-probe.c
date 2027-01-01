// SPDX-License-Identifier: GPL-2.0-only
/* Read the J10 RAM effect timeout via the vendor FF_CUSTOM ABI. No playback. */
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int open_haptic(void)
{
	glob_t paths = {0};
	int found = -1;

	if (glob("/dev/input/event*", 0, NULL, &paths)) {
		globfree(&paths);
		errno = ENODEV;
		return -1;
	}
	for (size_t i = 0; i < paths.gl_pathc; i++) {
		char name[128] = {0};
		int fd = open(paths.gl_pathv[i], O_RDWR | O_CLOEXEC);

		if (fd < 0)
			continue;
		if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) > 0 &&
		    (!strcmp(name, "awinic_haptic") || !strcmp(name, "aw8697_haptic"))) {
			printf("node=%s name=%s\n", paths.gl_pathv[i], name);
			found = fd;
			break;
		}
		close(fd);
	}
	globfree(&paths);
	if (found < 0)
		errno = ENODEV;
	return found;
}

static int check_ram(int fd, int id, int expected_ms)
{
	int16_t data[3] = {id, -1, -1};
	struct ff_effect effect = {
		.id = -1,
		.type = FF_PERIODIC,
		.u.periodic = {
			.waveform = FF_CUSTOM,
			.custom_len = 3,
			.custom_data = data,
		},
	};

	if (ioctl(fd, EVIOCSFF, &effect) < 0) {
		perror("EVIOCSFF");
		return -1;
	}
	if (ioctl(fd, EVIOCRMFF, effect.id) < 0) {
		perror("EVIOCRMFF");
		return -1;
	}
	printf("effect=%d returned=%d sec=%d ms=%d expected_ms=%d erased=1\n",
	       id, data[0], data[1], data[2], expected_ms);
	return data[0] != id || data[1] != 0 || data[2] != expected_ms;
}

int main(void)
{
	int fd = open_haptic();
	int mismatches = 0;

	if (fd < 0) {
		perror("open J10 haptics");
		return 2;
	}
	for (int id = 4; id <= 5; id++) {
		int rc = check_ram(fd, id, id == 4 ? 28 : 20);

		if (rc < 0) {
			close(fd);
			return 2;
		}
		mismatches += rc;
	}
	close(fd);
	printf("mismatches=%d\n", mismatches);
	return mismatches != 0;
}
