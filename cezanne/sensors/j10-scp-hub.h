/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SCP_HUB_H
#define J10_SCP_HUB_H

#include <linux/types.h>

/* MMIO resources are owned by the SCP core and valid until stop returns.
 * Attach before releasing reset, with the PLL running and old IRQs drained.
 * Disable/synchronize IRQs and stop before reset, clock gating or unmapping.
 * The core handles other pins and supplies the SPM post-RX hook.
 */
struct j10_scp_mbox {
	void __iomem *base;
	void __iomem *set;
	void __iomem *clr;
};

struct j10_scp_link {
	struct j10_scp_mbox mbox[5];
	void *priv;
	int (*awake)(void *priv);
	void (*relax)(void *priv);
	/* IRQ callbacks must copy payloads and queue work without reentry. */
	void (*before_clear)(void);
	void (*system_ready)(void *priv);
	void (*ready)(void *priv);
	void (*push)(void *priv, u32 wp, u64 timestamp, u64 counter);
	void (*chre)(void *priv, const u8 *data, unsigned int bytes);
};

int j10_scp_hub_start(const struct j10_scp_link *link);
void j10_scp_hub_drain(void);
void j10_scp_hub_stop(const struct j10_scp_link *link);
/* Return the consumed IRQ mask. IRQ status is supplied by the core. */
u32 j10_scp_hub_irq(unsigned int mbox, u32 status);
/* Process context only. Call from the ready work item to publish the FIFO. */
int j10_scp_hub_configure(void);
struct data_unit_t;
/* Drain in push order until zero. Pass the notification wp, never a live wp. */
int j10_scp_hub_read(u32 wp, struct data_unit_t *events, unsigned int capacity);
int mtk_nanohub_ipi_sync(unsigned char *buffer, unsigned int len);
int j10_scp_chre_write(const u8 *buf, unsigned int len);
int j10_scp_chre_consumed(unsigned int bytes);
#endif
