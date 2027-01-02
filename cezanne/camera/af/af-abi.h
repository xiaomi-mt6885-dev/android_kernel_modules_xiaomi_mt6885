/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_AF_ABI_H
#define J10_AF_ABI_H

#include <linux/types.h>
#include <linux/ioctl.h>

struct j10_motor_name {
	__u8 name[32];
};

struct j10_motor_info {
	__u32 position, macro, inf;
	__u8 moving, opened, sr, reserved;
};

#define J10_AF_INFO      _IOR('A', 0, struct j10_motor_info)
#define J10_AF_MOVE      _IOW('A', 1, __u32)
#define J10_AF_INF       _IOW('A', 2, __u32)
#define J10_AF_MACRO     _IOW('A', 3, __u32)
#define J10_AF_MODEL     _IOW('A', 10, struct j10_motor_name)
#define J10_AF_PARK      _IOW('A', 11, __u32)
#define J10_AF_POWER     _IOW('A', 13, __u32)
#define J10_AF_INIT      _IOW('A', 16, __u32)
#define J10_AF_GETMODEL  _IOWR('A', 17, struct j10_motor_name)

#endif
