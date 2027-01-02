/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_PUMP_TELEMETRY_H
#define J10_PUMP_TELEMETRY_H

#include <linux/swab.h>
#include "sample.h"

static int pump_format_alarms(char *buf, int a)
{
	return sysfs_emit(buf,
		"bat_ovp_alarm=%d bat_ocp_alarm=%d bus_ovp_alarm=%d "
		"bus_ocp_alarm=%d bat_ucp_alarm=%d adc_done=%d\n",
		!!(a & BQ2597X_BAT_OVP_ALM_STAT_MASK),
		!!(a & BQ2597X_BAT_OCP_ALM_STAT_MASK),
		!!(a & BQ2597X_BUS_OVP_ALM_STAT_MASK),
		!!(a & BQ2597X_BUS_OCP_ALM_STAT_MASK),
		!!(a & BQ2597X_BAT_UCP_ALM_STAT_MASK),
		!!(a & BQ2597X_ADC_DONE_STAT_MASK));
}

struct pump_channel {
	u8 reg, disable, present, thermal_disable;
};

struct pump_config {
	u8 control, disabled, sense;
};

/* Never start a conversion. Only query unlatched configuration registers
 * needed for the selected channel on a positively identified BQ25968.
 */
static int pump_config_read(struct i2c_client *client, const struct pump_status *s,
			    const struct pump_channel *ch, struct pump_config *cfg)
{
	u32 mohm;
	int v;

	if (s->id != BQ25968_DEVICE_ID)
		return -ENODEV;
	if (!(s->alarms & BQ2597X_ADC_DONE_STAT_MASK) ||
	    (ch->present && !(s->alarms & ch->present)) ||
	    (s->ctrl & ch->thermal_disable))
		return -ENODATA;
	v = i2c_smbus_read_byte_data(client, BQ2597X_REG_14);
	if (v < 0)
		return v;
	if (!(v & BQ2597X_ADC_EN_MASK) || (v & BQ2597X_ADC_RATE_MASK))
		return -ENODATA;
	cfg->control = v;
	if (ch->reg != BQ2597X_REG_16) {
		v = i2c_smbus_read_byte_data(client, BQ2597X_REG_15);
		if (v < 0)
			return v;
	}
	if (v & ch->disable)
		return -ENODATA;
	cfg->disabled = v;
	cfg->sense = 0;
	if (ch->reg == BQ2597X_REG_20) {
		if (of_property_read_u32(client->dev.of_node,
					 "ti,bq2597x,sense-resistor-mohm", &mohm) || mohm != 5)
			return -ENODATA;
		v = i2c_smbus_read_byte_data(client, BQ2597X_REG_2B);
		if (v < 0)
			return v;
		if (!(v & BQ2597X_SET_IBAT_SNS_RES_MASK))
			return -ENODATA;
		cfg->sense = v;
	}
	return 0;
}

static int pump_decode(const struct pump_channel *ch, u16 word, int *value)
{
	int raw = (s16)swab16(word);

	/* Reject rails and an all-ones read, as in the J10 supply observer. */
	if (raw == -32768 || raw == 32767 || word == 0xffff)
		return -ENODATA;
	switch (ch->reg) {
	case BQ2597X_REG_18:
	case BQ2597X_REG_1A:
	case BQ2597X_REG_1C:
	case BQ2597X_REG_1E:
		if (raw <= 0)
			return -ENODATA;
		break;
	case BQ2597X_REG_26:
		if (raw < -80 || raw > 300)
			return -ENODATA;
		raw *= 5; /* 0.5 degrees C per code, in tenths of a degree. */
		break;
	}
	*value = raw;
	return 0;
}

static int pump_adc_read(struct i2c_client *client, const struct pump_status *start,
			 const struct pump_channel *ch, int *value)
{
	struct pump_config a, b;
	struct pump_status end;
	int word, ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_READ_WORD_DATA))
		return -EOPNOTSUPP;
	ret = pump_config_read(client, start, ch, &a);
	if (ret)
		return ret;
	word = i2c_smbus_read_word_data(client, ch->reg);
	if (word < 0)
		return word;
	ret = pump_sample(client, &end);
	if (ret)
		return ret;
	ret = pump_config_read(client, &end, ch, &b);
	if (ret)
		return ret;
	if (a.control != b.control || a.disabled != b.disabled || a.sense != b.sense ||
	    start->ctrl != end.ctrl || start->alarms != end.alarms ||
	    start->faults != end.faults)
		return -ENODATA;
	return pump_decode(ch, word, value);
}

#endif
