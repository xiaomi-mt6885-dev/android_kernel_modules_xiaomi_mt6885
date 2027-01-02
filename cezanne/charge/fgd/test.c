// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdbool.h>
#include <limits.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "stock.h"
enum { POWER_SUPPLY_STATUS_UNKNOWN, POWER_SUPPLY_STATUS_CHARGING,
	POWER_SUPPLY_STATUS_DISCHARGING, POWER_SUPPLY_STATUS_NOT_CHARGING,
	POWER_SUPPLY_STATUS_FULL };
#include "j10-fgd.h"

static struct {
	int debug_d0_c_en, debug_d0_c_value, debug_d0_v_en, debug_d0_v_value;
	int debug_uisoc_en, debug_uisoc_value;
} ec;
#define get_ec() (&ec)
#define bm_err(...) ((void)0)
#include "custom.inc"

static int raw, fail, calls;
static int read_value(unsigned int cmd, int *out)
{
	assert(cmd != J10_PID);
	calls++;
	*out = raw;
	return fail;
}

int main(void)
{
	struct fgd_nl_msg_t msg = {
		.identity = FGD_NL_MAGIC, .fgd_cmd = FG_DAEMON_CMD_SET_DAEMON_PID,
		.fgd_data_len = 4,
	};
	unsigned int pid = 1256;
	struct j10_session sess = {};
	struct j10_fgd_reply out;
	const size_t hdr = offsetof(struct fgd_nl_msg_t, fgd_data);
	unsigned int i;
	const struct { unsigned int cmd; int in, expected; } test[] = {
		{FG_DAEMON_CMD_IS_BAT_EXIST, 1, 1}, {FG_DAEMON_CMD_GET_TEMPERTURE, 412, 41},
		{FG_DAEMON_CMD_IS_CHARGER_EXIST, 1, 1}, {FG_DAEMON_CMD_IS_BAT_CHARGING, -63, 0},
		{FG_DAEMON_CMD_GET_CHARGER_STATUS, POWER_SUPPLY_STATUS_NOT_CHARGING, -1},
		{FG_DAEMON_CMD_GET_FG_CURRENT_AVG, -405000, -4050},
		{FG_DAEMON_CMD_GET_FG_TIME, 12345, 12345}, {FG_DAEMON_CMD_GET_VBAT, 4200000, 42000},
		{FG_DAEMON_CMD_GET_FG_HW_CAR, -3120, -3120},
		{FG_DAEMON_CMD_IS_BAT_PLUGOUT, 0, 0},
		{FG_DAEMON_CMD_GET_SHUTDOWN_DURATION_TIME, 2, 2},
		{FG_DAEMON_CMD_GET_BAT_PLUG_OUT_TIME, 31, 31},
		{FG_DAEMON_CMD_GET_IS_FG_INITIALIZED, 1, 1},
		{FG_DAEMON_CMD_GET_ZCV, 41123, 41123},
		{FG_DAEMON_CMD_GET_FG_CURRENT_IAVG_VALID, 0, 0},
		{FG_DAEMON_CMD_GET_RTC_UI_SOC, 55, 55},
		{FG_DAEMON_CMD_GET_CON0_SOC, 42, 42},
		{FG_DAEMON_CMD_GET_NVRAM_FAIL_STATUS, 1, 1},
		{FG_DAEMON_CMD_GET_RTC_INVALID, 0, 0},
	};
#define RUN(n) j10_fgd_dispatch(&msg, (n), pid, &sess, read_value, &out)
	assert(hdr == FGD_NL_MSG_T_HDR_LEN && hdr == sizeof(struct j10_fgd));
	assert(FGD_NL_MSG_MAX_LEN == J10_FGD_LIMIT && NETLINK_FGD == J10_NL_FGD);
	for (i = 0; i < hdr + 4; i++)
		assert(RUN(i) == -EINVAL);
	assert(RUN(sizeof(msg)) == -EINVAL && sess.owner == 0);
	msg.fgd_subcmd_para1 = hdr;
	assert(RUN(sizeof(msg)) == -EPERM && sess.owner == 0);
	memcpy(msg.fgd_data, &pid, 4);
	assert(!RUN(hdr+4) && sess.owner == pid && out.hdr.len == 0);
	assert(!RUN(hdr+4) && sess.owner == pid);
	pid++;
	memcpy(msg.fgd_data, &pid, 4);
	assert(RUN(hdr+4) == -EBUSY && sess.owner == pid - 1);
	j10_release(&sess, pid);
	assert(sess.owner == pid - 1);
	j10_release(&sess, pid - 1);
	assert(!sess.owner && !RUN(hdr+4) && sess.owner == pid);
	msg.fgd_ret_data_len = 4;
	for (i = 0; i < sizeof(test) / sizeof(test[0]); i++) {
		msg.fgd_cmd = test[i].cmd;
		msg.fgd_data_len = msg.fgd_cmd == J10_TEMP;
		raw = test[i].in;
		fail = -EIO;
		assert(RUN(sizeof(msg)) == -EIO && !out.hdr.len);
		fail = 0;
		assert(!RUN(hdr + msg.fgd_data_len) && out.hdr.len == 4 &&
		       out.hdr.cmd == test[i].cmd && out.hdr.identity == FGD_NL_MAGIC &&
		       out.value == test[i].expected);
	}
	assert(calls == 38);
	assert(j10_convert(J10_PLUGOUT_TIME, 32, &raw) == -ENODATA);
	assert(j10_convert(J10_CON0_SOC, 101, &raw) == -ENODATA);
	assert(j10_convert(J10_RTC_UI_SOC, -1, &raw) == -ENODATA);
	assert(j10_convert(J10_IAVG_VALID, 2, &raw) == -ENODATA);
	assert(j10_convert(J10_ZCV, 0, &raw) == -ENODATA);
	assert(j10_convert(J10_SHUTDOWN_TIME, -1, &raw) == -ERANGE);
	const struct { unsigned int cmd; int (*fn)(int); } custom[] = {
		{FG_DAEMON_CMD_GET_AGING_FACTOR_CUST, get_customized_aging_factor},
		{FG_DAEMON_CMD_GET_D0_C_SOC_CUST, get_customized_d0_c_soc},
		{FG_DAEMON_CMD_GET_D0_V_SOC_CUST, get_customized_d0_v_soc},
		{FG_DAEMON_CMD_GET_UISOC_CUST, get_customized_uisoc},
	};
	for (i = 0; i < 4; i++) {
		msg.fgd_cmd = custom[i].cmd;
		msg.fgd_data_len = 3;
		assert(RUN(hdr+4) == -EINVAL);
		msg.fgd_data_len = 4;
		for (int val = 0; val <= 10000; val++) {
			memcpy(msg.fgd_data, &val, 4);
			assert(!RUN(hdr + 4) && out.hdr.len == 4);
			assert(out.value == custom[i].fn(val));
		}
	}
	int high = INT_MAX;
	memcpy(msg.fgd_data, &high, 4);
	msg.fgd_cmd = FG_DAEMON_CMD_GET_AGING_FACTOR_CUST;
	assert(RUN(hdr+4) == -ERANGE);
	msg.fgd_cmd = FG_DAEMON_CMD_GET_VBAT;
	msg.fgd_data_len = 0;
	assert(calls == 38);
	pid++;
	assert(RUN(sizeof(msg)) == -EPERM);
	pid--;
	msg.fgd_ret_data_len = 3;
	assert(RUN(sizeof(msg)) == -EMSGSIZE);
	msg.fgd_ret_data_len = ~0u;
	assert(RUN(sizeof(msg)) == -EINVAL);
	msg.fgd_ret_data_len = 4;
	msg.fgd_cmd = FG_DAEMON_CMD_SET_KERNEL_SOC;
	assert(RUN(sizeof(msg)) == -EOPNOTSUPP);
	msg.identity = 0;
	assert(RUN(sizeof(msg)) == -EINVAL && calls == 38);
	puts("PASS FGD 4.14 layout, PID ownership and release, 19 reads, 40004 stock custom comparisons, 19 I/O errors, short frames and write rejection");
}
