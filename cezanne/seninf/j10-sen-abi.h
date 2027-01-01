/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SEN_ABI_H
#define J10_SEN_ABI_H
/* J10 native kd_seninf.h, kd_seninf_define.h and kd_imgsensor_define.h. */
struct sen_ranges {
	unsigned int digital, digital_len, analog, analog_len, gpio, gpio_len;
};

struct sen_freqs {
	unsigned char count;
	unsigned char pad[3];
	unsigned int mhz[10];
};

struct sen_mclk {
	unsigned char on, pad[3];
	unsigned int mhz;
	unsigned char tg, reserved[3];
};

#define SEN_RANGES	_IOWR('s', 40, struct sen_ranges)
#define SEN_SET_MCLK	_IOWR('s', 60, struct sen_mclk)
#define SEN_FREQS	_IOWR('s', 100, struct sen_freqs)
#define SEN_CUR_FREQ	_IOWR('s', 105, unsigned int)

/* Do not include the two SMI subcommon pages at the end of the stock
 * 0xa000 range. Only the MUX words of the first page are populated.
 */
static const struct sen_ranges sen_abi = {
	.digital = 0x1a004000, .digital_len = 0x8000,
	.analog = 0x11c80000, .analog_len = 0x10000,
	.gpio = ~0u,
};

enum sen_window { WINDOW_INVALID, WINDOW_MUX, WINDOW_ANA };
static inline enum sen_window sen_window_id(unsigned long pgoff, unsigned long size)
{
	if (pgoff == (sen_abi.digital >> 12) && size == sen_abi.digital_len)
		return WINDOW_MUX;
	if (pgoff == (sen_abi.analog >> 12) && size == sen_abi.analog_len)
		return WINDOW_ANA;
	return WINDOW_INVALID;
}

/* The boot loader is already supplying CAMTG1 at UNIVPLL / 13 / 8.
 * Never disable that clock on close, or configure the other modules.
 */
static inline int sen_check_tg(const struct sen_mclk *m, unsigned int cfg)
{
	if (m->on > 1)
		return -EINVAL;
	if (m->tg || m->mhz != 24)
		return -EOPNOTSUPP;
	return (cfg & 0x00870000) == 0x00010000 ? 0 : -EHOSTDOWN;
}

#define SEN_MUX_EN	0x410
#define SEN_MUX_AUX	0x4a0
#define SEN_MUX_AUX2	0x4a8
#define SEN_MUX_RESET	0xffffu
#define SEN_MUX_MASK	0x1fffu

#endif
