/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_MMOPP_H
#define J10_MMOPP_H

#include <linux/types.h>

struct device;

enum j10_mm_domain {
	J10_MM_DISP, J10_MM_MDP, J10_MM_CAM, J10_MM_IMG, J10_MM_IMG2,
	J10_MM_VENC, J10_MM_VDEC, J10_MM_DPE, J10_MM_IPE, J10_MM_CCU,
	J10_MM_COUNT,
};

#define J10_MM_STEPS 4
#define J10_DDR_UNREQ 7

struct j10_mmopp_plan {
	u32 khz[J10_MM_COUNT];
	u32 mux_id[J10_MM_COUNT], source_id[J10_MM_COUNT];
	u32 vcore_uv;
	u8 step, vcore_opp, ddr_opp, dvfsrc_opp;
	bool mm_requested, ddr_requested;
};

/* Borrowed for the duration of a module dependency. Remove all frequency
 * QoS requests before releasing the dependency. OPP lookups are in Hz.
 * PM QoS min/max frequencies use kHz. This endpoint has no hardware clock.
 */
struct device *j10_mmopp_device(unsigned int domain);

/* Sleepable constraint lookup. Pass a stock DDR OPP index 0..6, fastest
 * first, or J10_DDR_UNREQ. A successful plan is a prediction only. No vote
 * is applied to the hardware. Discard the entire result on any error.
 */
int j10_mmopp_resolve(unsigned int ddr, struct j10_mmopp_plan *out);

#endif
