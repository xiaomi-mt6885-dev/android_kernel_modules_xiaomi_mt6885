/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_ADSP_LAYOUT_H
#define J10_ADSP_LAYOUT_H
/* LK updates both properties together on production Cezanne boots. */
static inline int j10_adsp_layout(unsigned long long base, unsigned long long size,
				  unsigned int audio)
{
	if (!((size == 0x1000000 && audio == 0x5c0000) ||
	      (size == 0x9c0000 && audio == 0x575000)))
		return -EINVAL;
	if ((base & 0xffff) || base < 0x40000000 || base > 0x80000000 - size ||
	    (base < 0x56e00000 && base + size > 0x56000000))
		return -ERANGE;
	return 0;
}
#endif
