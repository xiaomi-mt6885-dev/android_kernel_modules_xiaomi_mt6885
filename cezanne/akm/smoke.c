// SPDX-License-Identifier: GPL-2.0-only
/* Build with aarch64-linux-gnu-gcc -static -iquote ../stock/include/uapi/linux */
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "akm09970.h"

static int sample(int fd, uint8_t rate)
{
	struct akm09970_platform_data p = { .sensor_mode = rate, .sensor_state = 1 };
	struct pollfd event = { .fd = fd, .events = POLLIN };
	int i;

	if (ioctl(fd, AKM_IOC_SET_MODE, &p) || ioctl(fd, AKM_IOC_SET_ACTIVE, &p))
		return 1;
	for (i = 0; i < 8; i++) {
		if (poll(&event, 1, 750) != 1 || !(event.revents & POLLIN) ||
		    ioctl(fd, AKM_IOC_GET_SENSEDATA, &p) || p.sensor_mode != rate ||
		    !p.sensor_state || AKM_ERRADC_IS_HIGH(p.data[0]) ||
		    AKM_ERRXY_IS_HIGH(p.data[1]))
			return 1;
	}
	printf("%u Hz: 8 events, XYZ %02x%02x %02x%02x %02x%02x\n", rate,
	       p.data[2], p.data[3], p.data[4], p.data[5], p.data[6], p.data[7]);
	p.sensor_state = 0;
	return ioctl(fd, AKM_IOC_SET_ACTIVE, &p) || poll(&event, 1, 120) != 0;
}

int main(void)
{
	int fd = open("/dev/akm09970", O_RDWR | O_CLOEXEC);
	int rc = fd < 0 || sample(fd, 20) || sample(fd, 50) || sample(fd, 100);

	if (fd >= 0)
		close(fd);
	puts(rc ? "FAIL" : "PASS");
	return rc;
}
