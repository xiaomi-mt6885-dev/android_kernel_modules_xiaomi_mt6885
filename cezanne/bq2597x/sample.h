/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_PUMP_SAMPLE_H
#define J10_PUMP_SAMPLE_H

#include "bq25970_reg.h"

struct pump_status {
	const char *model;
	int id;
	int ctrl;
	int alarms;
	int faults;
};

/* Keep individual byte transactions. Adjacent registers include clear-on-read
 * flags at 0x0e and 0x11. The converter register at 0x0a also mixes flags
 * with live data. Never use an address fallback or scan a register range.
 */
static int pump_sample(struct i2c_client *client, struct pump_status *s)
{
	int v;

	if (client->adapter->nr != 9 || client->addr != 0x66 ||
	    (client->flags & (I2C_CLIENT_TEN | I2C_CLIENT_PEC | I2C_CLIENT_SCCB)))
		return -ENODEV;
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_READ_BYTE_DATA))
		return -EOPNOTSUPP;

	v = i2c_smbus_read_byte_data(client, BQ2597X_REG_13);
	if (v < 0)
		return v;
	switch (v) {
	case SC8551_DEVICE_ID:
		s->model = "SC8551";
		break;
	case BQ25968_DEVICE_ID:
		s->model = "BQ25968";
		break;
	case BQ25970_DEVICE_ID:
		s->model = "BQ25970";
		break;
	default:
		return -ENODEV;
	}
	s->id = v;
	v = i2c_smbus_read_byte_data(client, BQ2597X_REG_0C);
	if (v < 0)
		return v;
	if ((v & BQ2597X_MS_MASK) >> BQ2597X_MS_SHIFT != BQ2597X_MS_STANDALONE)
		return -ENODEV;
	s->ctrl = v;

	v = i2c_smbus_read_byte_data(client, BQ2597X_REG_0D);
	if (v < 0)
		return v;
	s->alarms = v;

	v = i2c_smbus_read_byte_data(client, BQ2597X_REG_10);
	if (v < 0)
		return v;
	s->faults = v;
	return 0;
}

static int pump_format(char *buf, const struct pump_status *s)
{
	int a = s->alarms, f = s->faults;

	return sysfs_emit(buf,
		"model=%s id=0x%02x charge_en=%d adapter=%d battery=%d "
		"int_stat=0x%02x fault_stat=0x%02x "
		"bat_ovp=%d bat_ocp=%d bus_ovp=%d bus_ocp=%d "
		"ts_alarm=%d ts_bat_fault=%d ts_bus_fault=%d die_alarm=%d\n",
		s->model, s->id, !!(s->ctrl & BQ2597X_CHG_EN_MASK),
		!!(a & BQ2597X_ADAPTER_INSERT_STAT_MASK),
		!!(a & BQ2597X_VBAT_INSERT_STAT_MASK), a, f,
		!!(f & BQ2597X_BAT_OVP_FLT_STAT_MASK),
		!!(f & BQ2597X_BAT_OCP_FLT_STAT_MASK),
		!!(f & BQ2597X_BUS_OVP_FLT_STAT_MASK),
		!!(f & BQ2597X_BUS_OCP_FLT_STAT_MASK),
		!!(f & BQ2597X_TSBUS_TSBAT_ALM_STAT_MASK),
		!!(f & BQ2597X_TSBAT_FLT_STAT_MASK),
		!!(f & BQ2597X_TSBUS_FLT_STAT_MASK),
		!!(f & BQ2597X_TDIE_ALM_STAT_MASK));
}

#endif
