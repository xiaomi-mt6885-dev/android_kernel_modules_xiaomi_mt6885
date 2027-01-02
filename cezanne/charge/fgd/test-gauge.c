// SPDX-License-Identifier: GPL-2.0-only
/* Host replay of the actual MT6359P read path in a single latch window. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <limits.h>
#include <errno.h>
#include "j10-gauge-read.h"

typedef int64_t s64;
typedef uint8_t u8;
#define BIT(n) (1u << (n))
#define READ_ONCE(v) (v)
#define div_s64(a, b) ((s64)(a) / (b))
#define do_div(a, b) ((a) /= (b))
#define check_mul_overflow __builtin_mul_overflow
#define bm_debug(gm, ...) do { if (0) printf(__VA_ARGS__); } while (0)
static int sign_extend32(unsigned int raw, int bit)
{
	return (int32_t)((raw ^ BIT(bit)) - BIT(bit));
}

static struct mtk_battery {
	struct { int car_tune_value; } fg_cust_data;
	int pl_shutdown_time;
	bool is_probe_done, disableGM30, in_sleep;
} gm = {{1000}, 2, true};
static struct mtk_gauge {
	struct mtk_battery *gm;
	struct { int r_fg_value, is_bat_plugout, bat_plug_out_time, rtc_invalid; } hw_status;
	struct { int current_1, current_avg, current_avg_sign, current_avg_valid; } fg_hw_info;
	void *regmap;
	bool ops_lock;
} board = { &gm, {50, 0, 31, 0} }, *j10_reader;
static bool j10_reader_lock;
static void mutex_lock(bool *lock) { assert(!*lock); *lock = true; }
static void mutex_unlock(bool *lock) { assert(*lock); *lock = false; }
static struct {
	unsigned int regs[0x1100];
	int calls, fail, windows;
	bool latched;
	u8 rtc;
} io;
static int step(void) { return ++io.calls == io.fail ? -EIO : 0; }
static int pre_gauge_update(struct mtk_gauge *g)
{
	assert(!io.latched);
	io.latched = true;
	io.windows++;
	return step();
}
static int post_gauge_update(struct mtk_gauge *g)
{
	assert(io.latched);
	io.latched = false;
	return step();
}
static int regmap_read(void *map, unsigned int addr, unsigned int *value)
{
	if (step())
		return -EIO;
	*value = io.regs[addr];
	return 0;
}
static u8 get_rtc_spare_fg_value(struct mtk_gauge *g) { return io.rtc; }
static int coulomb_get(struct mtk_gauge *g, void *unused, int *out)
{
	assert(j10_reader_lock && g->ops_lock);
	*out = -4321;
	return 0;
}
#include "gauge.inc"

static int read_cmd(unsigned int cmd)
{
	int out;
	assert(!j10_gauge_read(cmd, &out));
	assert(!j10_reader_lock && !board.ops_lock && !io.latched);
	return out;
}

int main(void)
{
	int out, expected;

	assert(j10_gauge_read(J10_CAR, &out) == -ENODEV);
	j10_reader = &board;
	gm.in_sleep = true;
	assert(j10_gauge_read(J10_CAR, &out) == -EAGAIN);
	gm.in_sleep = false;
	assert(read_cmd(J10_CAR) == -4321);
	assert(read_cmd(J10_PLUGOUT) == 0 && read_cmd(J10_PLUGOUT_TIME) == 31);
	assert(read_cmd(J10_SHUTDOWN_TIME) == 2);
	assert(read_cmd(J10_RTC_INVALID) == 0);
	io.rtc = 0x80 | 56;
	assert(read_cmd(J10_RTC_UI_SOC) == 56);
	board.hw_status.is_bat_plugout = 1;
	assert(j10_gauge_read(J10_RTC_UI_SOC, &out) == -ENODATA);
	board.hw_status.is_bat_plugout = 0;
	io.rtc = 0;
	assert(j10_gauge_read(J10_RTC_UI_SOC, &out) == -ENODATA);
	io.regs[PMIC_RG_SYSTEM_INFO_CON0_ADDR] = (67 << 9) | 16;
	assert(read_cmd(J10_CON0_SOC) == 67 && read_cmd(J10_NVRAM_FAIL) == 1);
	io.regs[PMIC_FG_RSTB_STATUS_ADDR] = 0xfff1;
	assert(read_cmd(J10_FG_INITIALIZED) == 1);
	io.regs[PMIC_AUXADC_ADC_OUT_FGADC_PCHR_ADDR] = 0xc000;
	assert(read_cmd(J10_ZCV) == 31500);
	assert(j10_gauge_read(0, &out) == -EOPNOTSUPP);
	for (unsigned int i = 0; i < 65536; i++) {
		io.regs[PMIC_FG_CURRENT_OUT_ADDR] = i;
		expected = ((int)i - (i > 32767 ? 65535 : 0)) * 610352LL / 100000;
		io.windows = 0;
		assert(!j10_read_current(&board, true, &out) && out == expected);
		assert(io.windows == 1 && !board.fg_hw_info.current_avg_valid);
		assert(board.fg_hw_info.current_avg_sign == (expected < 0));
		assert(!j10_read_current(&board, false, &out) && out == expected);
		assert(io.windows == 2);
	}
	assert(read_cmd(J10_IAVG_VALID) == 0);
	for (int i = -40000; i <= 40000; i++) {
		unsigned int bits = (unsigned int)i & 0x0fffffff;
		io.regs[PMIC_FG_IAVG_VLD_ADDR] = (bits >> 16) | 0x8000;
		io.regs[PMIC_FG_IAVG_15_00_ADDR] = bits & 0xffff;
		assert(!j10_read_current(&board, true, &out));
		assert(out == i * 305176LL / 100000);
		assert(board.fg_hw_info.current_avg_valid);
	}
	assert(read_cmd(J10_IAVG_VALID) == 1);
	for (int valid = 0; valid <= 1; valid++) {
		io.regs[PMIC_FG_IAVG_VLD_ADDR] = valid << 15;
		for (int i = 1; i <= 4; i++) {
			io.calls = io.windows = 0;
			io.fail = i;
			out = -99;
			board.fg_hw_info.current_avg = 789;
			assert(j10_gauge_read(J10_IAVG_VALID, &out) == -EIO);
			assert(out == -99 && board.fg_hw_info.current_avg == 789);
			assert(io.windows == 1 && !io.latched);
			assert(!j10_reader_lock && !board.ops_lock);
		}
	}
	io.fail = 0;
	io.regs[PMIC_FG_IAVG_VLD_ADDR] = 0x8800;
	assert(j10_read_current(&board, true, &out) == -ERANGE);
	gm.fg_cust_data.car_tune_value = INT_MAX;
	assert(j10_read_current(&board, true, &out) == -ERANGE);
	board.hw_status.r_fg_value = 0;
	assert(j10_read_current(&board, true, &out) == -EINVAL);
	puts("PASS MT6359P 65536 fallback and instantaneous samples, 80001 IAVG, 8 I/O faults, RTC, CAR, ZCV, CON0 and state checks");
}
