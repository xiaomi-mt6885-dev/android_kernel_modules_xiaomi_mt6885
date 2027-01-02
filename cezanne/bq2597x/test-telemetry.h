/* SPDX-License-Identifier: GPL-2.0-only */
/* Include the stock conversion in the test binary, never in the module. */
struct bq2597x { int chip_vendor, reg; u16 word; };
static int bq2597x_read_word(struct bq2597x *bq, int reg, u16 *value)
{
	assert(reg == bq->reg);
	*value = bq->word;
	return 0;
}
#define SC8551 1
#define kernel_neon_begin() abort()
#define kernel_neon_end() abort()
static int sc8551_adc_lsb[9];
#include "stock-adc.h"

static const struct kernel_param *const params[ADC_MAX_NUM] = {
	[ADC_IBUS] = &param_ibus_ma,
	[ADC_VBUS] = &param_vbus_mv,
	[ADC_VAC] = &param_vac_mv,
	[ADC_VOUT] = &param_vout_mv,
	[ADC_VBAT] = &param_vbat_mv,
	[ADC_IBAT] = &param_ibat_ma,
	[ADC_TBUS] = &param_tsbus_raw,
	[ADC_TBAT] = &param_tsbat_raw,
	[ADC_TDIE] = &param_tdie_decic,
};

static void conversion(void)
{
	struct bq2597x stock = {};
	int ch, code;

	assert(ADC_MAX_NUM == 9);
	for (ch = 0; ch < ADC_MAX_NUM; ch++) {
		const struct pump_channel *desc = params[ch]->arg;

		stock.reg = desc->reg;
		for (code = 0; code <= 65535; code++) {
			int raw, got = 123456, ret;

			stock.word = code;
			assert(!bq2597x_get_adc_data(&stock, ch, &raw));
			ret = pump_decode(desc, code, &got);
			if (raw == -32768 || raw == 32767 || raw == -1 ||
			    (ch == ADC_TDIE && (raw < -80 || raw > 300)) ||
			    ((ch >= ADC_VBUS && ch <= ADC_VBAT) && raw <= 0))
				assert(ret == -ENODATA && got == 123456);
			else
				assert(!ret && got == raw * (ch == ADC_TDIE ? 5 : 1));
		}
	}
	puts("PASS 589824 codes vs 4.14 BQ25968 word conversion with validity bounds");
}

static void check_alarms(int i)
{
	char want[128];

	query(&param_alarms, 0, 4);
	snprintf(want, sizeof(want),
		 "bat_ovp_alarm=%d bat_ocp_alarm=%d bus_ovp_alarm=%d "
		 "bus_ocp_alarm=%d bat_ucp_alarm=%d adc_done=%d\n",
		 !!(i & 128), !!(i & 64), !!(i & 32), !!(i & 16), !!(i & 8), i & 1);
	assert(!strcmp(buf, want));
}

static void telemetry(void)
{
	const int required[] = {4, 4, 4, 2, 2, 2, 4, 2, 0};
	const int change[] = {0x06, 0x80, 0x80, 1, 0x10, 0x80, 0x10};
	int ch, i;

	data[1] = data[3] = 0;
	for (ch = 0; ch < ADC_MAX_NUM; ch++) {
		const struct kernel_param *param = params[ch];
		int bytes = ch == ADC_IBUS ? 5 : ch == ADC_IBAT ? 7 : 6;
		int count = bytes * 2 + 1;

		expected_reg = 0x16 + 2 * ch;
		data[2] = 7;
		data[0] = 0;
		query(param, -ENODEV, 4);
		data[0] = 0x10;
		query(param, -ENODEV, 4);
		data[0] = 0x16;
		client.dev.driver = &client;
		query(param, -EBUSY, 0);
		client.dev.driver = NULL;
		word_support = 0;
		query(param, -EOPNOTSUPP, 4);
		word_support = 1;
		data[2] = 6; /* J10 PC port, no completed conversion */
		query(param, -ENODATA, 4);
		if (required[ch]) {
			data[2] = 7 ^ required[ch];
			query(param, -ENODATA, 4);
		}
		data[2] = 7;
		if (ch >= ADC_TBUS) {
			data[1] = 4 >> (ch - ADC_TBUS);
			query(param, -ENODATA, 4);
			data[1] = 0;
		}
		data[4] = 0;
		query(param, -ENODATA, 5);
		data[4] = 0xc0;
		query(param, -ENODATA, 5);
		data[4] = 0x80;
		if (ch == ADC_IBUS) {
			data[4] |= 1;
			query(param, -ENODATA, 5);
			data[4] = 0x80;
		} else {
			data[5] = 256 >> ch;
			query(param, -ENODATA, 6);
			data[5] = 0;
		}
		if (ch == ADC_IBAT) {
			sense = -1;
			query(param, -ENODATA, 6);
			sense = 2;
			query(param, -ENODATA, 6);
			sense = 5;
			data[6] = 0;
			query(param, -ENODATA, 7);
			data[6] = 2;
		}
		word = swab16(50);
		query(param, 0, count);
		assert(!strcmp(buf, ch == ADC_TDIE ? "250\n" : "50\n"));
		for (failure = 0; failure < count; failure++)
			query(param, -EREMOTEIO, failure + 1);
		failure = -1;
		for (i = 0; i < bytes; i++) {
			flip_index = i;
			flip_mask = change[i];
			query(param, i ? -ENODATA : -ENODEV, i ? count : bytes + 5);
		}
		flip_index = -1;
		word = 0xffff;
		query(param, -ENODATA, count);
	}
	puts("PASS all 9 ADC paths, 256 alarm patterns, all bus failures, disabled and unstable samples");
}
