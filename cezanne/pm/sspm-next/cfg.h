/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SSPM_CFG_H
#define J10_SSPM_CFG_H
#include "layout.h"

#define J10_SSPM_CFG_SEMA 0x048U

struct j10_cfg_status {
	u32 raw;
	unsigned int semaphore0;
};

static inline int j10_cfg_decode(u32 raw, struct j10_cfg_status *out)
{
	/* Stock helper uses flag 0 -> hardware bit (0 * 2) + 1. */
	out->raw = raw;
	out->semaphore0 = !!(raw & (1U << 1));
	return 0;
}
#endif
