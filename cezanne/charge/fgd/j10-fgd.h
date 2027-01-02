// SPDX-License-Identifier: GPL-2.0-only
/* 4.14 battery_cezanne, mtk_battery_internal.h, Fg_daemon_cmds. */
#ifndef J10_FGD_H
#define J10_FGD_H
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
	J10_PLUG = 14,
	J10_CHARGING = 24,
	J10_STATUS = 25,
	J10_IAVG = 33,
	J10_TIME = 35,
	J10_AGING = 51,
	J10_D0_C = 52,
	J10_D0_V = 53,
	J10_UISOC = 54,
	J10_VBAT = 81,
};

struct j10_fgd_reply {
	struct j10_fgd hdr;
	int value;
};

typedef int (*j10_read_fn)(unsigned int cmd, int *value);

/* Inputs use the power_supply class units, except time in boot seconds. */
static int j10_convert(unsigned int cmd, int raw, int *out)
{
	switch (cmd) {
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
			    unsigned int *owner, j10_read_fn read_value,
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
		*owner = id;
		return 0;
	}
	if (sender != *owner)
		return -EPERM;
	switch (in.cmd) {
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
