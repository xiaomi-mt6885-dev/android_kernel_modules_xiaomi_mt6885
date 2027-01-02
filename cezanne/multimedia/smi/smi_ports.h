/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SMI_PORTS_H
#define J10_SMI_PORTS_H
#include <linux/types.h>
#define J10_SMI_LARB_COUNT 21
#define J10_SMI_COMMON_COUNT 11
static const u8 j10_smi_port_count[J10_SMI_LARB_COUNT] = {
	15, 15, 6, 6, 11, 8, 0, 27, 27, 29, 0, 29, 0, 12, 6, 5, 17, 17, 17, 4, 6,
};
static const u8 j10_smi_tf_larb[J10_SMI_LARB_COUNT] = {
	0x00, 0x04, 0x00, 0x04, 0x08, 0x08, 0x00, 0x0c, 0x0c, 0x10, 0x00, 0x10,
	0x00, 0x19, 0x19, 0x00, 0x1c, 0x1c, 0x14, 0x14, 0x15,
};
static inline int j10_smi_m4u_owner(unsigned int larb)
{
	if (larb == 0 || larb == 1 || larb == 5 || larb == 7 || larb == 11 ||
	    larb == 14 || larb == 17 || larb == 19 || larb == 20)
		return 0;
	if (larb == 2 || larb == 3 || larb == 4 || larb == 8 || larb == 9 ||
	    larb == 13 || larb == 16 || larb == 18)
		return 1;
	return -1;
}
static inline bool j10_smi_port_valid(unsigned int larb, unsigned int port)
{
	return larb < J10_SMI_LARB_COUNT && port < j10_smi_port_count[larb] &&
		j10_smi_m4u_owner(larb) >= 0;
}
#endif
