/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_PUMP_H
#define J10_PUMP_H

/* Use the existing driver's address, mode and non-destructive status guards. */
#include "sample.h"

enum j10_adc_id { J10_IBUS, J10_VBUS, J10_VBAT, J10_IBAT, J10_TDIE };

static const struct j10_channel {
	u8 reg, disable, present;
} channels[] = {
	[J10_IBUS] = { BQ2597X_REG_16, BQ2597X_IBUS_ADC_DIS_MASK, BQ2597X_ADAPTER_INSERT_STAT_MASK },
	[J10_VBUS] = { BQ2597X_REG_18, BQ2597X_VBUS_ADC_DIS_MASK, BQ2597X_ADAPTER_INSERT_STAT_MASK },
	[J10_VBAT] = { BQ2597X_REG_1E, BQ2597X_VBAT_ADC_DIS_MASK, BQ2597X_VBAT_INSERT_STAT_MASK },
	[J10_IBAT] = { BQ2597X_REG_20, BQ2597X_IBAT_ADC_DIS_MASK, BQ2597X_VBAT_INSERT_STAT_MASK },
	[J10_TDIE] = { BQ2597X_REG_26, BQ2597X_TDIE_ADC_DIS_MASK, 0 },
};

static int j10_live(struct i2c_client *c, struct pump_status *s)
{
	int ret = pump_sample(c, s);

	if (ret)
		return ret;
	return s->id == BQ25968_DEVICE_ID ? 0 : -ENODEV;
}

static int j10_health(int faults)
{
	if (faults & (BQ2597X_BAT_OVP_FLT_STAT_MASK | BQ2597X_BUS_OVP_FLT_STAT_MASK))
		return POWER_SUPPLY_HEALTH_OVERVOLTAGE;
	if (faults & (BQ2597X_BAT_OCP_FLT_STAT_MASK | BQ2597X_BUS_OCP_FLT_STAT_MASK))
		return POWER_SUPPLY_HEALTH_OVERCURRENT;
	if (faults & BQ2597X_TDIE_ALM_STAT_MASK)
		return POWER_SUPPLY_HEALTH_OVERHEAT;
	/* A thermistor fault or warning alone does not identify hot vs cold. */
	if (faults)
		return POWER_SUPPLY_HEALTH_UNSPEC_FAILURE;
	return POWER_SUPPLY_HEALTH_GOOD;
}

/* Strictly observe a continuous, completed conversion. Avoid the clearing
 * status registers 0x0a, 0x0e and 0x11. Never start a conversion.
 */
static int j10_gate(struct i2c_client *c, unsigned int ch, const struct pump_status *s)
{
	const struct j10_channel *adc = &channels[ch];
	int cfg, disabled, sense;

	if (!(s->alarms & BQ2597X_ADC_DONE_STAT_MASK) ||
	    (adc->present && !(s->alarms & adc->present)) ||
	    (ch == J10_TDIE && (s->ctrl & BQ2597X_TDIE_DIS_MASK)))
		return -ENODATA;
	cfg = i2c_smbus_read_byte_data(c, BQ2597X_REG_14);
	if (cfg < 0)
		return cfg;
	if (!(cfg & BQ2597X_ADC_EN_MASK) || (cfg & BQ2597X_ADC_RATE_MASK))
		return -ENODATA;
	disabled = ch == J10_IBUS ? cfg : i2c_smbus_read_byte_data(c, BQ2597X_REG_15);
	if (disabled < 0)
		return disabled;
	if (disabled & adc->disable)
		return -ENODATA;
	if (ch == J10_IBAT) {
		sense = i2c_smbus_read_byte_data(c, BQ2597X_REG_2B);
		if (sense < 0)
			return sense;
		if (!(sense & BQ2597X_SET_IBAT_SNS_RES_MASK))
			return -ENODATA;
	}
	return cfg;
}

static int j10_decode_adc(unsigned int ch, u16 word, int *out)
{
	/* The original BQ25968 path reads one swapped signed word. SC8551
	 * has different scaling and is rejected during identification.
	 */
	int raw = (s16)swab16(word);

	if (ch >= ARRAY_SIZE(channels))
		return -EINVAL;
	if (raw == -32768 || raw == 32767 || word == 0xffff)
		return -ENODATA;
	if (ch == J10_TDIE) {
		/* 0.5 C per code. Report tenths of a degree C. */
		if (raw < -80 || raw > 300)
			return -ENODATA;
		*out = raw * 5;
	} else {
		if ((ch == J10_VBUS || ch == J10_VBAT) && raw <= 0)
			return -ENODATA;
		*out = raw * 1000;
	}
	return 0;
}

static int j10_adc(struct i2c_client *c, unsigned int ch, int *out)
{
	struct pump_status a, b;
	int cfg, word, ret;

	if (ch >= ARRAY_SIZE(channels))
		return -EINVAL;
	if (!i2c_check_functionality(c->adapter, I2C_FUNC_SMBUS_READ_WORD_DATA))
		return -ENODATA;
	ret = j10_live(c, &a);
	if (ret)
		return ret;
	cfg = j10_gate(c, ch, &a);
	if (cfg < 0)
		return cfg;
	word = i2c_smbus_read_word_data(c, channels[ch].reg);
	if (word < 0)
		return word;
	ret = j10_live(c, &b);
	if (ret)
		return ret;
	ret = j10_gate(c, ch, &b);
	if (ret < 0)
		return ret;
	if (ret != cfg || a.ctrl != b.ctrl || a.alarms != b.alarms || a.faults != b.faults)
		return -ENODATA;
	return j10_decode_adc(ch, word, out);
}

#endif
