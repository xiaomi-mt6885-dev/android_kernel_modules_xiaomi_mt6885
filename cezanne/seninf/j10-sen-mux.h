/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SEN_MUX_H
#define J10_SEN_MUX_H

/*
 * J10 SeninfDrvImp::init invokes disableCamMUX(0..12). Do this while
 * the domain is powered and owned, before exposing the snapshot. The
 * stock function performs one enable-word RMW per set bit. It does
 * not program either of the two auxiliary words on the disable path.
 */
static int sen_mux_init(struct sen *s, unsigned int *page)
{
	unsigned int en = rd(s, SEN, SEN_MUX_EN);
	unsigned int aux = rd(s, SEN, SEN_MUX_AUX);
	unsigned int aux2 = rd(s, SEN, SEN_MUX_AUX2);
	unsigned int i;

	/* Only the measured J10 reset signature is supported. */
	if (en != SEN_MUX_RESET || aux || aux2)
		return -EBUSY;
	for (i = 0; i < 13; i++) {
		unsigned int before = rd(s, SEN, SEN_MUX_EN);

		if (before != en || rd(s, SEN, SEN_MUX_AUX) != aux)
			return -EIO;
		en = before & ~(1u << i);
		wr(s, SEN, SEN_MUX_EN, en);
		if (rd(s, SEN, SEN_MUX_EN) != en ||
		    rd(s, SEN, SEN_MUX_AUX) != aux ||
		    rd(s, SEN, SEN_MUX_AUX2) != aux2)
			return -EIO;
	}
	page[SEN_MUX_EN / 4] = rd(s, SEN, SEN_MUX_EN);
	page[SEN_MUX_AUX / 4] = rd(s, SEN, SEN_MUX_AUX);
	page[SEN_MUX_AUX2 / 4] = rd(s, SEN, SEN_MUX_AUX2);
	if (page[SEN_MUX_EN / 4] != (SEN_MUX_RESET & ~SEN_MUX_MASK) ||
	    page[SEN_MUX_AUX / 4] || page[SEN_MUX_AUX2 / 4])
		return -EIO;
	return 0;
}

#endif
