// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "stock.h"
enum { POWER_SUPPLY_STATUS_UNKNOWN, POWER_SUPPLY_STATUS_CHARGING,
	POWER_SUPPLY_STATUS_DISCHARGING, POWER_SUPPLY_STATUS_NOT_CHARGING,
	POWER_SUPPLY_STATUS_FULL };
#include "j10-fgd.h"

static int mode, voltage, amp, failed = -1, snapshots;
static int get_boot_mode(void) { return mode; }
#include "boot.inc"

static int sample(unsigned int cmd, int *value)
{
	if ((int)cmd == failed)
		return -EIO;
	switch (cmd) {
	case J10_KPOC: *value = is_kernel_power_off_charging(); break;
	case J10_PTIM_VBAT: *value = voltage; break;
	case J10_PTIM_I: *value = amp; break;
	case J10_VBAT: *value = 3999999; break;
	case J10_CHARGING: *value = amp * 100; break;
	default: assert(0);
	}
	return 0;
}

static void capture(const void *tag, int n, const void *v, int nv,
		    const void *i, int ni, int boot, int mv10, int ma10)
{
	int result;

	mode = boot;
	assert(!j10_boot_value(J10_KPOC, tag, n, &result));
	assert(result == is_kernel_power_off_charging());
	assert(!j10_boot_value(J10_PTIM_VBAT, v, nv, &result) && result == mv10);
	assert(!j10_boot_value(J10_PTIM_I, i, ni, &result) && result == ma10);
	snapshots++;
}

int main(void)
{
	struct j10_session s = { .owner = 20 };
	struct j10_fgd_reply out;
	struct fgd_nl_msg_t msg = { .identity = FGD_NL_MAGIC, .fgd_ret_data_len = 4 };
	struct fgd_cmd_param_t_7 req = { .input = 99, .output = 88, .status = 77 };
	unsigned int tag[] = { 3, 0x41000802, 0, 2 };
	int value;
#define SEND(cmd) (msg.fgd_cmd = (cmd), j10_fgd_dispatch(&msg, sizeof(msg), 20, &s, sample, &out))
#include "replay.inc"
	for (mode = 0; mode < 256; mode++) {
		tag[2] = mode;
		int ret = j10_boot_value(J10_KPOC, tag, sizeof(tag), &value);
		if (mode > DONGLE_BOOT) {
			assert(ret == -ENODATA);
			continue;
		}
		assert(!ret && value == is_kernel_power_off_charging());
		assert(!SEND(FG_DAEMON_CMD_IS_KPOC) && out.value == value && out.hdr.len == 4);
	}
	tag[2] = 0;
	for (int i = 0; i < 20; i++)
		if (i != 16)
			assert(j10_boot_value(J10_KPOC, tag, i, &value) < 0);
	for (int i = 0; i < 4; i++) {
		tag[i] ^= 0x8000;
		assert(j10_boot_value(J10_KPOC, tag, 16, &value) < 0);
		tag[i] ^= 0x8000;
	}
	assert(j10_boot_value(J10_KPOC, NULL, 16, &value) < 0);
	assert(j10_boot_value(J10_PTIM_VBAT, "-15", 3, &value) < 0);
	assert(j10_boot_value(J10_PTIM_VBAT, "60001", 5, &value) < 0);
	assert(j10_boot_value(J10_PTIM_I, "1111111111", 10, &value) < 0);
	assert(j10_boot_value(J10_PTIM_I, "-", 1, &value) < 0);
	for (int b = 0; b < 256; b++) {
		unsigned char bytes[] = { '2', b };
		int ret = j10_boot_value(J10_PTIM_I, bytes, 2, &value);
		assert(!ret == (b >= '0' && b <= '9'));
	}
	assert(SEND(FG_DAEMON_CMD_GET_PTIM_I) == -ENODATA);
	voltage = 36541;
	for (int a = -32768; a < 32768; a++) {
		char buf[24];
		int len = snprintf(buf, sizeof(buf), "%d", a);

		assert(!j10_boot_value(J10_PTIM_I, buf, len, &amp) && amp == a);
		assert(!SEND(FG_DAEMON_CMD_GET_PTIM_VBAT) && out.value == voltage);
		amp++;
		assert(!SEND(FG_DAEMON_CMD_GET_PTIM_I) && out.value == a);
	}
	for (int n = 12; n <= 13; n++) {
		failed = n;
		assert(SEND(FG_DAEMON_CMD_GET_PTIM_VBAT) == -EIO);
		assert(SEND(FG_DAEMON_CMD_GET_PTIM_I) == -ENODATA);
	}
	voltage = 0;
	failed = J10_VBAT;
	assert(SEND(FG_DAEMON_CMD_GET_PTIM_VBAT) == -EIO);
	failed = -1;
	assert(!SEND(FG_DAEMON_CMD_GET_PTIM_VBAT) && out.value == 39990);
	j10_release(&s, 20);
	assert(!s.owner && !s.ptim_ready && !s.ptim_i);
	s.owner = 20;
	assert(SEND(FG_DAEMON_CMD_GET_PTIM_I) == -ENODATA);
	msg.fgd_data_len = sizeof(req);
	msg.fgd_ret_data_len = sizeof(req);
	for (int type = 0; type <= FG_SET_DATA_MAX; type++) {
		req.type = type;
		memcpy(msg.fgd_data, &req, sizeof(req));
		amp = -2431;
		int ret = SEND(FG_DAEMON_CMD_COMMUNICATION_INT);
		if (type != FG_GET_DIFF_SOC_SET && type != FG_GET_CURR_1) {
			assert(ret == -EOPNOTSUPP && !out.hdr.len);
			continue;
		}
		struct fgd_cmd_param_t_7 expect = { .type = type,
			.output = type == FG_GET_CURR_1 ? amp : 1 };
		assert(!ret && out.hdr.len == sizeof(expect));
		assert(!memcmp(&out.comm, &expect, sizeof(expect)));
	}
	req.type = FG_GET_CURR_1;
	memcpy(msg.fgd_data, &req, sizeof(req));
	failed = J10_CHARGING;
	assert(SEND(FG_DAEMON_CMD_COMMUNICATION_INT) == -EIO && !out.hdr.len);
	msg.fgd_ret_data_len--;
	assert(SEND(FG_DAEMON_CMD_COMMUNICATION_INT) == -EMSGSIZE);
	msg.fgd_data_len--;
	assert(SEND(FG_DAEMON_CMD_COMMUNICATION_INT) == -EINVAL);
	printf("PASS %d LK snapshots, 256 boot modes, 65536 paired PTIM samples, fallback, release and %d COMM_INT types\n",
	       snapshots, FG_SET_DATA_MAX + 1);
}
