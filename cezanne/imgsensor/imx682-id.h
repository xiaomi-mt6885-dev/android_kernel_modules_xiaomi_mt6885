/* SPDX-License-Identifier: GPL-2.0-only */
/* J10 MAIN power sequencing, shared by the kernel and host fault tests. */
#ifndef J10_IMX682_ID_H
#define J10_IMX682_ID_H

#include <linux/errno.h>

#define IMX682_ID	0x0682
#define IMX682_ADDR	(0x34 >> 1)
#define MAIN_TG_PD	(1u << 23)
#define MAIN_TG_SEL	(7u << 16)
#define MAIN_TG_24	(1u << 16)
#define MAIN_TG_UPDATE	(1u << 22)
#define TG_CFG		0x060
#define TG_SET		0x064
#define TG_CLR		0x068
#define TG_UPDATE	0x004

/* Stock 4.14 clk-mt6885.c: univpll /13 /8. PCW is 22 bits (8.14),
 * REF = 26 MHz. Do not change a shared PLL or guess a frequency.
 */
static inline int j10_check_pll(unsigned int con0, unsigned int con1, unsigned int con3)
{
	if ((con0 & 0x800001) != 0x800001 || (con3 & 3) != 1)
		return -EHOSTDOWN;
	/* 2496 MHz is already in the VCO range. A postdivider would require
	 * a VCO above the MT6885 maximum of 3800 MHz.
	 */
	return (con1 & 0x073fffff) == (96u << 14) ? 0 : -ERANGE;
}

enum j10_rail { MAIN_AVDD, MAIN_DOVDD, MAIN_DVDD, MAIN_RAILS };
static const int j10_uv[MAIN_RAILS] = { 1804000, 1800000, 2900000 };

struct j10_cam;
static int tg_read(struct j10_cam *c, unsigned int *cfg);
static int tg_write(struct j10_cam *c, unsigned int reg, unsigned int bits);
static int check_source(struct j10_cam *c);
static int set_reset(struct j10_cam *c, int high);
static int set_pdn(struct j10_cam *c, int high);
static int get_mclk_pin(struct j10_cam *c);
static int set_mclk_pin(struct j10_cam *c, int enabled);
static int set_supply(struct j10_cam *c, enum j10_rail rail, int uv);
static int enable_supply(struct j10_cam *c, enum j10_rail rail);
static int verify_supply(struct j10_cam *c, enum j10_rail rail, int uv);
static int disable_supply(struct j10_cam *c, enum j10_rail rail);
static int lock_bus(struct j10_cam *c);
static void unlock_bus(struct j10_cam *c);
static int read_reg_byte(struct j10_cam *c, unsigned int reg, unsigned char *val);
static void wait_ms(struct j10_cam *c, unsigned int delay);

struct j10_result {
	unsigned int id;
	int read_complete;
	int cleanup_error;
	int unsafe;
	const char *stage;
};

static inline int tg_expect(struct j10_cam *c, unsigned int expected)
{
	unsigned int cfg;
	int ret = tg_read(c, &cfg);

	if (ret)
		return ret;
	return (cfg & (MAIN_TG_PD | MAIN_TG_SEL)) == expected ? 0 : -EIO;
}

/* Change only CAMTG1's source while the pad is disconnected. No RMW
 * against CLK_CFG_5 because it also contains MFG and CAMTG2.
 */
static inline int tg_select(struct j10_cam *c, unsigned int sel)
{
	int ret = tg_write(c, TG_CLR, MAIN_TG_SEL);

	if (!ret && sel)
		ret = tg_write(c, TG_SET, sel);
	if (!ret)
		ret = tg_write(c, TG_UPDATE, MAIN_TG_UPDATE);
	return ret ?: tg_expect(c, MAIN_TG_PD | sel);
}

static inline int tg_restore(struct j10_cam *c, unsigned int saved)
{
	int ret = tg_write(c, TG_SET, MAIN_TG_PD);
	unsigned int cfg;

	if (!ret)
		ret = tg_read(c, &cfg);
	if (ret)
		return ret;
	if (!(cfg & MAIN_TG_PD))
		return -EIO;
	/* Repeat UPDATE even on a failed initial select with stale readback. */
	if ((saved & MAIN_TG_SEL) != MAIN_TG_24)
		return tg_select(c, saved & MAIN_TG_SEL);
	return tg_expect(c, MAIN_TG_PD | MAIN_TG_24);
}

/* A transient teardown error still invalidates a measurement. Retry the
 * idempotent operation once, then continue all remaining shutdown steps.
 */
#define J10_OFF(call) do {						\
	int err__ = (call);						\
	if (err__) {							\
		if (!result->cleanup_error)				\
			result->cleanup_error = err__;			\
		if (call)						\
			result->unsafe = 1;						\
	}								\
} while (0)

static int j10_power_cycle(struct j10_cam *c, struct j10_result *result,
			   unsigned int saved)
{
	static const char *const names[] = { "AVDD", "DOVDD", "DVDD" };
	unsigned char id[2] = {};
	int ret, i, active = 0, touched_tg = 0, touched_mclk = 0;

	result->stage = "reset and power down";
	ret = set_reset(c, 0);
	if (!ret)
		ret = set_pdn(c, 0);
	if (ret)
		return ret;
	wait_ms(c, 1);
	/* AFVDD is IMGSENSOR_HW_PIN_UNDEF on MT6885. 4.14's PDN=Vol_1100
	 * means a logic-high GPIO switch, not another regulator request.
	 */
	for (i = 0; i < MAIN_RAILS; ++i) {
		result->stage = names[i];
		ret = set_supply(c, i, j10_uv[i]);
		if (ret)
			goto power_down;
		ret = enable_supply(c, i);
		if (ret)
			goto power_down;
		active++;
		ret = verify_supply(c, i, j10_uv[i]);
		if (ret)
			goto power_down;
	}
	wait_ms(c, 1);
	/* FAN53870 uses adapter 7. Never nest its transfers under bus 2. */
	result->stage = "I2C2 lock";
	ret = lock_bus(c);
	if (ret)
		goto power_down;
	result->stage = "PDN";
	ret = set_pdn(c, 1);
	if (ret)
		goto pdn_off;
	wait_ms(c, 2);
	result->stage = "CAMTG1";
	ret = check_source(c);
	if (!ret)
		ret = tg_expect(c, saved & (MAIN_TG_PD | MAIN_TG_SEL));
	if (ret)
		goto pdn_off;
	/* If LK is already running CAMTG1 at the required rate, leave both
	 * the gate and the selected source entirely under firmware ownership.
	 */
	if (saved & MAIN_TG_PD) {
		touched_tg = 1;
		if ((saved & MAIN_TG_SEL) != MAIN_TG_24)
			ret = tg_select(c, MAIN_TG_24);
		if (!ret)
			ret = tg_write(c, TG_CLR, MAIN_TG_PD);
	}
	if (!ret)
		ret = tg_expect(c, MAIN_TG_24);
	if (ret)
		goto clock_off;
	result->stage = "MCLK";
	touched_mclk = 1;
	ret = set_mclk_pin(c, 1);
	if (ret)
		goto clock_off;
	wait_ms(c, 3);
	result->stage = "release reset";
	ret = set_reset(c, 1);
	if (ret)
		goto reset;
	wait_ms(c, 5);
	result->stage = "verify clock";
	ret = check_source(c);
	if (!ret)
		ret = tg_expect(c, MAIN_TG_24);
	if (ret)
		goto reset;
	for (i = 0; i < 2; i++) {
		result->stage = i ? "0x0017" : "0x0016";
		ret = read_reg_byte(c, 0x0016 + i, &id[i]);
		if (ret != 2) {
			ret = ret < 0 ? ret : -EIO;
			goto reset;
		}
	}
	result->stage = "compare ID";
	result->read_complete = 1;
	result->id = ((unsigned int)id[0] << 8) | id[1];
	ret = result->id == IMX682_ID ? 0 : -ENODEV;
reset:
	J10_OFF(set_reset(c, 0));
	wait_ms(c, 5);
clock_off:
	if (touched_mclk)
		J10_OFF(set_mclk_pin(c, 0));
	if (touched_tg)
		J10_OFF(tg_restore(c, saved));
	wait_ms(c, 3);
pdn_off:
	J10_OFF(set_pdn(c, 0));
	wait_ms(c, 2);
	unlock_bus(c);
power_down:
	while (active) {
		--active;
		J10_OFF(disable_supply(c, active));
		if (active == MAIN_DVDD)
			wait_ms(c, 1);
	}
	wait_ms(c, 1);
	if (!ret)
		result->stage = "power down";
	return ret ?: result->cleanup_error;
}

static int check_restore(struct j10_cam *c, unsigned int saved)
{
	int ret = tg_expect(c, saved);

	if (!ret && !(saved & MAIN_TG_PD))
		ret = check_source(c);
	return ret;
}

static int j10_identify(struct j10_cam *c, struct j10_result *result)
{
	unsigned int saved;
	int ret, pin;

	*result = (struct j10_result){ .stage = "clock preflight" };
	ret = check_source(c);
	if (!ret)
		ret = tg_read(c, &saved);
	if (ret)
		return ret;
	saved &= MAIN_TG_PD | MAIN_TG_SEL;
	pin = get_mclk_pin(c);
	if (pin != 0 && pin != 1)
		return -EBUSY;
	/* J10 LK hands us selector 1, gate open, GPIO149 in CMMCLK0 mode.
	 * Do not take over another enabled source or a disconnected live TG.
	 */
	if (!(saved & MAIN_TG_PD) && (saved != MAIN_TG_24 || !pin))
		return -EBUSY;
	result->stage = "isolate MCLK";
	ret = set_mclk_pin(c, 0);
	if (!ret)
		ret = j10_power_cycle(c, result, saved);
	if (!ret)
		result->stage = "restore MCLK";
	/* Reconnect the pad only after all three rails are released, and
	 * only if the original clock is still present. Never route an
	 * unexpected live clock onto the pad, even on a failed transaction.
	 */
	J10_OFF(check_restore(c, saved));
	if (pin && !result->unsafe)
		J10_OFF(set_mclk_pin(c, 1));
	return ret ?: result->cleanup_error;
}
#undef J10_OFF
#endif
