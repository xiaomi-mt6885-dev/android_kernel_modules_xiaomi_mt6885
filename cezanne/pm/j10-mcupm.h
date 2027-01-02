/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_MCUPM_H
#define J10_MCUPM_H

#include <linux/errno.h>
#include <linux/types.h>

struct platform_device;

struct j10_mcupm_sample {
	u32 task;
	bool task_ready;
};

/* Stock MT6885 TASK_STA. INIT_FINISH=2 and WAIT=3 are the only
 * ready states. PAUSE=5 is the last documented state.
 */
static inline int j10_decode_task(u32 task, struct j10_mcupm_sample *sample)
{
	if (task > 5)
		return -EPROTO;
	sample->task = task;
	sample->task_ready = task == 2 || task == 3;
	return 0;
}

/* Call from the active MT6885 v1 owner in process context after successful
 * probe and IPI setup. Keep a device reference, hold no device lock, and
 * pass the owner's mcupm_mbox_read. A successful read diagnoses TASK_STA
 * only. It grants no permission to enter CPU or cluster power-down.
 */
int j10_mcupm_v1_snapshot(struct platform_device *owner,
			  int (*read_slot)(unsigned int, unsigned int,
					   void *, unsigned int),
			  struct j10_mcupm_sample *sample);

#endif
