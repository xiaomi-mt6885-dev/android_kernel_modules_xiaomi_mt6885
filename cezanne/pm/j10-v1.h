/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_V1_H
#define J10_V1_H

#define J10_NR_BOXES	5U
#define J10_V1_SLOTS	40U
#define J10_WINDOW	(J10_V1_SLOTS * 4)
#define J10_MCDI	3U
#define J10_TASK_SLOT	8U

/* J10 has no mbox0_init register. The four control ranges are aliases
 * shared by all boxes. Check every alias but acquire each just once.
 */
enum j10_mbox_res {
	J10_BASE,
	J10_SET,
	J10_CLR,
	J10_SEND,
	J10_RECV,
	J10_NR_RES,
};

static const u32 j10_v1_base[] = {
	[J10_BASE] = 0x1031fce0,
	[J10_SET] = 0x10300154,
	[J10_CLR] = 0x10300074,
	[J10_SEND] = 0x10300150,
	[J10_RECV] = 0x10300078,
};

static inline int j10_v1_check(unsigned int box, unsigned int res, u64 start, u64 size)
{
	u32 expected;

	if (box >= J10_NR_BOXES || res >= J10_NR_RES)
		return -EINVAL;
	expected = j10_v1_base[res];
	if (res == J10_BASE)
		expected += J10_WINDOW * box;
	if (start != expected || size != (res == J10_BASE ? J10_WINDOW : 4))
		return -EINVAL;
	return 0;
}

/* TOP_MUX_MCUPM uses CLK_CFG_15[25:24] and power-down bit 31.
 * INFRACFG_AO_MCUPM_CG is active low, MODULE_SW_CG_0_STA[7].
 */
static inline int j10_v1_running(u32 cfg15, u32 infra0)
{
	if ((cfg15 & (1U << 31)) || (infra0 & (1U << 7)))
		return -EAGAIN;
	if (((cfg15 >> 24) & 3) == 3)
		return -ENODATA;
	return 0;
}

struct j10_v1_ops {
	void *priv;
	int (*clock)(void *priv);
	u32 (*read)(void *priv, unsigned int box, unsigned int byte);
};

/* Read-only transport. The programming path does not exist in this build. */
static inline int j10_v1_task(const struct j10_v1_ops *ops, struct j10_mcupm_sample *sample)
{
	u32 task;
	int ret;

	sample->task = ~0U;
	sample->task_ready = false;
	ret = ops->clock(ops->priv);
	if (ret)
		return ret;
	task = ops->read(ops->priv, J10_MCDI, J10_TASK_SLOT * 4);
	ret = ops->clock(ops->priv);
	if (ret)
		return ret;
	return j10_decode_task(task, sample);
}

#endif
