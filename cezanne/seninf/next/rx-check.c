// SPDX-License-Identifier: GPL-2.0-only
/* Private diagnostic. Open performs one power cycle on the live board. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "rx-abi.h"

int main(void)
{
	static const unsigned int ids[] = { 11, 43, 23, 24, 25, 26, 62, 63 };
	struct rx_pair pair;
	int fd = open("/dev/j10-sen-rx", O_RDWR | O_CLOEXEC);

	if (fd < 0) {
		perror("open j10-sen-rx");
		return 1;
	}
	if (ioctl(fd, J10_RX_PAIR, &pair)) {
		perror("receiver pair");
		close(fd);
		return 1;
	}
	for (unsigned int n = 0; n < 2; n++) {
		const struct rx_sample *s = &pair.snap[n];
		printf("sample %u top=%08x/%08x cam=%08x/%08x mux=%08x irq=%08x/%08x\n",
		       n, s->top_mux[0], s->top_mux[1], s->cam_mux[0], s->cam_mux[1],
		       s->enable, s->irq_enable, s->irq);
		for (unsigned int i = 0; i < RX_PORTS; i++) {
			const struct rx_port *r = &s->port[i];
			printf("CSI%u ctrl=%08x/%08x en=%08x irq=%08x packets=%08x mux=%08x/%08x size=%08x\n",
			       i + 1, r->ctrl, r->csi_ctrl, r->enable, r->irq, r->packets,
			       r->mux, r->mux_irq, r->size);
		}
	}
	for (unsigned int i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		unsigned int khz = ids[i];
		if (ioctl(fd, SEN_CSI_CLK, &khz)) {
			fprintf(stderr, "CKGEN %u failed (%s)\n", ids[i], strerror(errno));
			close(fd);
			return 1;
		}
		printf("CKGEN %u = %u kHz%s\n", ids[i], khz, khz ? "" : " (gated)");
		if (i < 2 && !khz) {
			close(fd);
			return 1;
		}
	}
	return close(fd) != 0;
}
