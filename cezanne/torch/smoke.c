// SPDX-License-Identifier: GPL-2.0-only
/* aarch64-linux-gnu-gcc -static -I../stock/drivers/misc/mediatek/flashlight */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "flashlight.h"

#define DEV "/dev/flashlight"
#define TIMEOUT_MS 300

static int check(int fd, int type, int ct, unsigned long cmd, int value,
		 int expected_rc, int expected_arg)
{
	struct flashlight_user_arg arg = { type, ct, value };
	int rc = ioctl(fd, cmd, &arg);

	if (rc == expected_rc && (rc < 0 || arg.arg == expected_arg))
		return 0;
	fprintf(stderr, "type=%d ct=%d cmd=%lu in=%d rc=%d arg=%d errno=%d\n",
		type, ct, _IOC_NR(cmd), value, rc, arg.arg, rc < 0 ? errno : 0);
	return 1;
}

static int query(int fd, int ct)
{
	int i;

	if (check(fd, 1, ct, FLASH_IOC_GET_PROTOCOL_VERSION, 0, 2, 0) ||
	    check(fd, 1, ct, FLASH_IOC_GET_MAX_TORCH_DUTY, 0, 0, 3) ||
	    check(fd, 1, ct, FLASH_IOC_GET_DUTY_NUMBER, 0, 0, 4) ||
	    check(fd, 1, ct, FLASH_IOC_GET_DUTY_CURRENT, 4, -1, 0) ||
	    check(fd, 1, ct, FLASH_IOC_GET_PRE_ON_TIME_MS, 0, -1, 0) ||
	    check(fd, 2, ct, FLASH_IOC_GET_PROTOCOL_VERSION, 0, -1, 0) ||
	    check(fd, 1, 3, FLASH_IOC_GET_PROTOCOL_VERSION, 0, -1, 0))
		return 1;
	for (i = 0; i < 4; i++)
		if (check(fd, 1, ct, FLASH_IOC_GET_DUTY_CURRENT, i, 0, 25 * (i + 1)))
			return 1;
	printf("ct=%d protocol=2 torch=0..3 currents=25/50/75/100 mA\n", ct);
	return 0;
}

static int lights(int active_ct)
{
	char path[80];
	int ct, value;
	FILE *f;

	for (ct = 1; ct <= 2; ct++) {
		snprintf(path, sizeof(path), "/sys/class/leds/torch-light%d/brightness", ct - 1);
		f = fopen(path, "r");
		if (!f) {
			perror(path);
			return 1;
		}
		if (fscanf(f, "%d", &value) != 1)
			value = -1;
		fclose(f);
		if (value < 0 || (value > 0) != (ct == active_ct)) {
			fprintf(stderr, "%s=%d expected active ct=%d\n", path, value, active_ct);
			return 1;
		}
	}
	return 0;
}

static int set(int fd, int ct, unsigned long cmd, int value)
{
	return check(fd, 1, ct, cmd, value, 0, value);
}

static int pulse(int ct)
{
	int fd, i;

	if (lights(0))
		return 1;
	fd = open(DEV, O_RDWR);
	if (fd < 0) {
		perror(DEV);
		return 1;
	}
	if (set(fd, ct, FLASHLIGHTIOC_X_SET_DRIVER, 1) ||
	    set(fd, ct, FLASH_IOC_SET_SCENARIO, FLASHLIGHT_SCENARIO_FLASHLIGHT) ||
	    set(fd, ct, FLASH_IOC_SET_TIME_OUT_TIME_MS, TIMEOUT_MS) ||
	    check(fd, 1, ct, FLASH_IOC_SET_DUTY, 4, -1, 0) ||
	    set(fd, ct, FLASH_IOC_SET_DUTY, 0))
		goto fail;

	/* Manual off, timer expiry and release while still lit. */
	for (i = 0; i < 3; i++) {
		if (set(fd, ct, FLASH_IOC_SET_ONOFF, 1) || usleep(80000) || lights(ct))
			goto fail;
		if (i == 0 && set(fd, ct, FLASH_IOC_SET_ONOFF, 0))
			goto fail;
		if (i == 1 && usleep((TIMEOUT_MS + 50 - 80) * 1000))
			goto fail;
		if (i == 2) {
			int rc = close(fd);

			fd = -1;
			if (rc)
				goto fail;
		}
		if (lights(0))
			goto fail;
	}
	printf("ct=%d manual off, timeout and close passed\n", ct);
	return 0;
fail:
	if (fd < 0) {
		fd = open(DEV, O_RDWR);
		if (fd >= 0)
			set(fd, ct, FLASHLIGHTIOC_X_SET_DRIVER, 1);
	}
	if (fd >= 0) {
		set(fd, ct, FLASH_IOC_SET_ONOFF, 0);
		close(fd);
	}
	lights(0);
	return 1;
}

int main(int argc, char **argv)
{
	int fd, rc;

	if (argc > 2 || (argc == 2 && strcmp(argv[1], "--pulse"))) {
		fprintf(stderr, "usage: %s [--pulse]\n", argv[0]);
		return 2;
	}
	fd = open(DEV, O_RDONLY);
	if (fd < 0) {
		perror(DEV);
		return 1;
	}
	rc = query(fd, 1) || query(fd, 2);
	close(fd);
	if (!rc && argc == 2)
		rc = pulse(1) || pulse(2);
	puts(rc ? "FAIL" : "PASS");
	return rc;
}
