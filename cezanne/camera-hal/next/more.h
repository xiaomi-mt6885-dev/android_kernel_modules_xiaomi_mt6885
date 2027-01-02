/* SPDX-License-Identifier: GPL-2.0-only */
/* MAIN C-PHY, after successful sensor identification. */
#define J10_VC_INFO	3082
#define J10_PD_INFO	3086
#define J10_PD_CAP	3089
#define J10_START_NS	3128
#define J10_BINNING	3131
#define J10_FRAME_CTRL	3137
#define J10_AWB_REQ	3138

struct j10_extra_mode {
	__u32 cap, awb, start_ns, binning, sync, margin;
};
#include "descriptors.h"

#ifndef DEVICE_TEST
static int j10_extra_feature(__u32 f)
{
	return f == J10_VC_INFO || f == J10_PD_INFO || f == J10_PD_CAP ||
	       f == J10_START_NS || f == J10_BINNING || f == J10_FRAME_CTRL ||
	       f == J10_AWB_REQ;
}

static int j10_extra(__u32 f, void __user *buf, void __user *lenp, __u32 len)
{
	static const unsigned char empty[sizeof(j10_pd)] = {};
	const struct j10_extra_mode *m;
	__u64 slots[3] = {}, mode;
	__u32 size;

	if ((len != 16 && len != 24) || (f == J10_FRAME_CTRL && len != 24))
		return -EINVAL;
	if (copy_from_user(slots, buf, len))
		return -EFAULT;
	mode = slots[f == J10_BINNING ? 1 : 0];
	if (mode >= ARRAY_SIZE(j10_extra_modes))
		return -EOPNOTSUPP;
	m = &j10_extra_modes[mode];
	switch (f) {
	case J10_VC_INFO:
	case J10_PD_INFO: {
		/* Stock v1_1 zeroes the destination before invoking the sensor.
		 * No-data scenarios leave the entire destination zeroed.
		 */
		const unsigned char *data = f == J10_VC_INFO ? j10_vc : j10_pd;

		size = f == J10_VC_INFO ? sizeof(j10_vc) : sizeof(j10_pd);
		return copy_to_user(u64_to_user_ptr(slots[1]), m->cap ? data : empty,
				    size) ? -EFAULT : 0;
	}
	case J10_BINNING:
		/* This one takes the scenario in slot 1 and shrinks the reply. */
		size = sizeof(m->binning);
		return copy_to_user(buf, &m->binning, size) ||
		       copy_to_user(lenp, &size, sizeof(size)) ? -EFAULT : 0;
	case J10_FRAME_CTRL:
		slots[1] = m->sync;
		slots[2] = m->margin;
		break;
	case J10_PD_CAP:
		slots[1] = m->cap;
		break;
	case J10_AWB_REQ:
		slots[1] = m->awb;
		break;
	case J10_START_NS:
		slots[1] = m->start_ns;
		break;
	default:
		return -EOPNOTSUPP;
	}
	return copy_to_user((__u64 __user *)buf + 1, slots + 1,
			    f == J10_FRAME_CTRL ? 16 : 8) ? -EFAULT : 0;
}
#endif
