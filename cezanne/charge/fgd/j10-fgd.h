// SPDX-License-Identifier: GPL-2.0-only
/* 4.14 battery_cezanne, mtk_battery_internal.h, Fg_daemon_cmds. */
#ifndef J10_FGD_H
#define J10_FGD_H
#include "j10-gauge-read.h"
#define J10_NL_FGD 26
#define J10_FGD_MAGIC 2015060303u
#define J10_FGD_LIMIT 9200u

struct j10_fgd {
	unsigned int cmd, subcmd, arg1, arg2, len, ret_len, identity;
};

enum j10_fgd_cmd {
	J10_PID = 1,
	J10_PRESENT = 4,
	J10_TEMP = 10,
	J10_PTIM_VBAT = 12,
	J10_PTIM_I = 13,
	J10_PLUG = 14,
	J10_CHARGING = 24,
	J10_STATUS = 25,
	J10_IAVG = 33,
	J10_TIME = 35,
	J10_AGING = 51,
	J10_D0_C = 52,
	J10_D0_V = 53,
	J10_UISOC = 54,
	J10_KPOC = 55,
	J10_VBAT = 81,
	J10_COMM_INT = 85,
};

struct j10_comm_int {
	int type, input, output, status;
};

struct j10_fgd_reply {
	struct j10_fgd hdr;
	union {
		int value;
		struct j10_comm_int comm;
	};
};

struct j10_session {
	unsigned int owner;
	int ptim_i;
	bool ptim_ready;
};

static void j10_release(struct j10_session *session, unsigned int port)
{
	if (session->owner == port)
		*session = (struct j10_session){};
}

/* MT6885 LK emits little-endian boot tags and unterminated decimal PTIM. */
static inline int j10_boot_value(unsigned int cmd, const void *data, int len, int *out)
{
	const unsigned char *bytes = data;
	int i, val = 0;
	bool negative;

	if (!data || len <= 0)
		return -ENODATA;
	if (cmd == J10_KPOC) {
		unsigned int tag[4];

		if (len != sizeof(tag))
			return -EINVAL;
		memcpy(tag, data, sizeof(tag));
		if (tag[0] != 3 || tag[1] != 0x41000802 ||
		    tag[2] > 10 || tag[3] != 2)
			return -ENODATA;
		*out = tag[2] == 8 || tag[2] == 9;
		return 0;
	}
	if (cmd != J10_PTIM_VBAT && cmd != J10_PTIM_I)
		return -EOPNOTSUPP;
	if (len > 9)
		return -ERANGE;
	negative = bytes[0] == '-';
	if (negative && (cmd == J10_PTIM_VBAT || len == 1))
		return -EINVAL;
	for (i = negative; i < len; ++i) {
		if (bytes[i] < '0' || bytes[i] > '9')
			return -EINVAL;
		val = val * 10 + bytes[i] - '0';
	}
	if (cmd == J10_PTIM_VBAT && val > 60000)
		return -ERANGE;
	*out = negative ? -val : val;
	return 0;
}

typedef int (*j10_read_fn)(unsigned int cmd, int *value);

/* Direct MT6359P commands are already in stock units. */
static int j10_convert(unsigned int cmd, int raw, int *out)
{
	switch (cmd) {
	case J10_PLUGOUT:
	case J10_FG_INITIALIZED:
	case J10_IAVG_VALID:
	case J10_NVRAM_FAIL:
	case J10_RTC_INVALID:
	case J10_KPOC:
	case J10_PRESENT:
	case J10_PLUG:
		if (raw != 0 && raw != 1)
			return -ENODATA;
		*out = raw;
		break;
	case J10_TEMP:
		if (raw < -400 || raw > 1250)
			return -ENODATA;
		*out = raw / 10;
		break;
	case J10_CHARGING:
		*out = raw > 0;
		break;
	case J10_STATUS:
		if (raw <= POWER_SUPPLY_STATUS_UNKNOWN || raw > POWER_SUPPLY_STATUS_FULL)
			return -ENODATA;
		*out = raw == POWER_SUPPLY_STATUS_NOT_CHARGING ? -1 : 0;
		break;
	case J10_IAVG:
		*out = raw / 100;
		break;
	case J10_CAR:
		*out = raw;
		break;
	case J10_RTC_UI_SOC:
	case J10_CON0_SOC:
		if (raw < 0 || raw > 100)
			return -ENODATA;
		*out = raw;
		break;
	case J10_PLUGOUT_TIME:
		if (raw < 0 || raw > 31)
			return -ENODATA;
		*out = raw;
		break;
	case J10_ZCV:
		if (raw <= 0 || raw > 60000)
			return -ENODATA;
		*out = raw;
		break;
	case J10_SHUTDOWN_TIME:
	case J10_TIME:
		if (raw < 0)
			return -ERANGE;
		*out = raw;
		break;
	case J10_VBAT:
		if (raw <= 0 || raw > 6000000)
			return -ENODATA;
		*out = raw / 100;
		break;
	default:
		return -EOPNOTSUPP;
	}
	return 0;
}

/* No custom tables, interrupt configuration, SOC or RTC writes. */
static int j10_fgd_dispatch(const void *buf, size_t n, unsigned int sender,
			    struct j10_session *session, j10_read_fn read_value,
			    struct j10_fgd_reply *out)
{
	struct j10_fgd in;
	unsigned int id;
	int raw, ret;

	if (n < sizeof(in) || n > sizeof(in) + J10_FGD_LIMIT || !sender)
		return -EINVAL;
	memcpy(&in, buf, sizeof(in));
	if (in.identity != J10_FGD_MAGIC || in.len > n - sizeof(in) ||
	    in.ret_len > J10_FGD_LIMIT)
		return -EINVAL;
	memset(out, 0, sizeof(*out));
	out->hdr.identity = J10_FGD_MAGIC;
	out->hdr.cmd = in.cmd;
	if (in.cmd == J10_PID) {
		if ((!in.subcmd && in.arg1 != sizeof(in)) || in.len != sizeof(id))
			return -EINVAL;
		memcpy(&id, (const char *)buf + sizeof(in), sizeof(id));
		if (id != sender)
			return -EPERM;
		if (session->owner && session->owner != id)
			return -EBUSY;
		session->owner = id;
		return 0;
	}
	if (sender != session->owner)
		return -EPERM;
	switch (in.cmd) {
	case J10_COMM_INT: {
		struct j10_comm_int req;

		if (in.len != sizeof(req))
			return -EINVAL;
		if (in.ret_len < sizeof(req))
			return -EMSGSIZE;
		memcpy(&req, (const char *)buf + sizeof(in), sizeof(req));
		switch (req.type) {
		case 3: /* FG_GET_CURR_1, CURRENT_OUT in 0.1 mA */
			ret = read_value(J10_CHARGING, &raw);
			if (ret)
				return ret;
			out->comm.output = raw / 100;
			break;
		case 8: /* FG_GET_DIFF_SOC_SET, 0.01 percent on J10 */
			out->comm.output = 1;
			break;
		default:
			return -EOPNOTSUPP;
		}
		out->comm.type = req.type;
		out->hdr.len = sizeof(req);
		return 0;
	}
	case J10_PTIM_VBAT:
	case J10_PTIM_I:
		if (in.len)
			return -EINVAL;
		if (in.ret_len < sizeof(int))
			return -EMSGSIZE;
		/* The read-only endpoint never accepts SET_INIT_FLAG. Only
		 * supply LK's pair, never program an active impedance test.
		 */
		if (in.cmd == J10_PTIM_I) {
			if (!session->ptim_ready)
				return -ENODATA;
			out->value = session->ptim_i;
		} else {
			session->ptim_ready = false;
			ret = read_value(J10_PTIM_VBAT, &raw);
			if (ret)
				return ret;
			if (!raw) {
				ret = read_value(J10_VBAT, &raw);
				if (ret)
					return ret;
				raw = (raw / 1000) * 10;
			}
			if (raw <= 0 || raw > 60000)
				return -ENODATA;
			ret = read_value(J10_PTIM_I, &session->ptim_i);
			if (ret)
				return ret;
			session->ptim_ready = true;
			out->value = raw;
		}
		out->hdr.len = sizeof(int);
		return 0;
	case J10_AGING:
	case J10_D0_C:
	case J10_D0_V:
	case J10_UISOC:
		/* J10 production settings have all three engineering overrides off. */
		if (in.len != sizeof(raw))
			return -EINVAL;
		if (in.ret_len < sizeof(raw))
			return -EMSGSIZE;
		memcpy(&raw, (const char *)buf + sizeof(in), sizeof(raw));
		if (in.cmd == J10_AGING) {
			if (raw > INT_MAX - 100)
				return -ERANGE;
			raw += 100;
		}
		out->value = raw;
		out->hdr.len = sizeof(raw);
		return 0;
	case J10_TEMP:
		if (in.len != 1 && in.len != 4)
			return -EINVAL;
		break;
	case J10_CAR:
	case J10_SHUTDOWN_TIME:
	case J10_PLUGOUT_TIME:
	case J10_ZCV:
	case J10_RTC_UI_SOC:
	case J10_CON0_SOC:
	case J10_PLUGOUT:
	case J10_FG_INITIALIZED:
	case J10_IAVG_VALID:
	case J10_NVRAM_FAIL:
	case J10_RTC_INVALID:
	case J10_KPOC:
	case J10_PRESENT:
	case J10_PLUG:
	case J10_CHARGING:
	case J10_STATUS:
	case J10_IAVG:
	case J10_TIME:
	case J10_VBAT:
		if (in.len)
			return -EINVAL;
		break;
	default:
		return -EOPNOTSUPP;
	}
	if (in.ret_len < sizeof(int))
		return -EMSGSIZE;
	ret = read_value(in.cmd, &raw);
	if (ret)
		return ret;
	ret = j10_convert(in.cmd, raw, &out->value);
	if (ret)
		return ret;
	out->hdr.len = sizeof(out->value);
	return 0;
}
#endif
