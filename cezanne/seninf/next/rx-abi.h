/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_RX_ABI_H
#define J10_RX_ABI_H

/* Native stock kd_seninf.h. Input CKGEN ID, output kHz. */
#define SEN_ISP_CLK _IOWR('s', 80, unsigned int)
#define SEN_CSI_CLK _IOWR('s', 85, unsigned int)
#define RX_PORTS 8

struct rx_port {
	unsigned int ctrl, csi_ctrl, enable, irq, packets, mux, mux_irq, size;
};

struct rx_sample {
	unsigned int top_mux[2], cam_mux[2], enable, irq_enable, irq;
	unsigned int check[11];
	struct rx_port port[RX_PORTS];
};

/* Private diagnostic, not a stock HAL command. Two powered observations. */
struct rx_pair {
	struct rx_sample snap[2];
};
#define J10_RX_PAIR _IOR('J', 1, struct rx_pair)
#endif
