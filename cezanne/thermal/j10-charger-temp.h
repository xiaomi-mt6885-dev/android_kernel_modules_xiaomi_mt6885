/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_CHARGER_TEMP_H
#define J10_CHARGER_TEMP_H

/* Cezanne mtk_chg_type_det.c: 10k connector NTC, -40..125 C in 5 C steps. */
static const int j10_connector_ohms[] = {
	195652, 148171, 113347, 87559, 68237, 53650, 42506, 33892,
	27219, 22021, 17926, 14674, 12081, 10000, 8315, 6948,
	5833, 4917, 4161, 3535, 3014, 2586, 2228, 1925,
	1669, 1452, 1268, 1110, 974, 858, 758, 672, 596, 531,
};

static int j10_connector_mc(int raw, int *mc)
{
	const int *table = j10_connector_ohms;
	int mv, r, cold, hot, decic;
	unsigned int i;

	/* MT6360 TS reports 1250 uV/code. Reject rail faults before
	 * multiplying or dividing, including an open 1.8 V divider.
	 */
	if (raw <= 0 || raw >= 1800000 / 1250)
		return -ERANGE;
	mv = raw * 1250 / 1000;
	r = 3900 * mv / (1800 - mv);
	if (r > table[0] || r < table[ARRAY_SIZE(j10_connector_ohms) - 1])
		return -ERANGE;

	for (i = 1; i < ARRAY_SIZE(j10_connector_ohms); i++) {
		cold = table[i - 1];
		hot = table[i];
		if (r < hot)
			continue;
		/* Truncate to signed tenths only after interpolation. */
		decic = (int)i * 50 - 400;
		*mc = ((decic - 50) * (r - hot) + decic * (cold - r)) /
		      (cold - hot) * 100;
		return 0;
	}
	return -ERANGE;
}

static int j10_junction_mc(int raw, int *mc)
{
	int c;

	/* Apply the MT6360 4.14 TEMP_JC offset after scaling. Limit
	 * to the 16-bit ADC report before doing signed arithmetic.
	 */
	if (raw < 0 || raw > 0xffff)
		return -ERANGE;
	c = (raw * 105 - 8000) / 100;
	if (c < -40 || c > 150)
		return -ERANGE;
	*mc = c * 1000;
	return 0;
}

#endif
