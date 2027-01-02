/* SPDX-License-Identifier: GPL-2.0-only */
/* MT6359P, J10 stock three-button headset. Shared with the host regression. */
#ifndef J10_ACCDET_STATE_H
#define J10_ACCDET_STATE_H
#include <linux/input-event-codes.h>

/* Stock J10 accdet.c maps UP and DW to these scan codes. */
#define J10_PREVIOUS 257
#define J10_NEXT     258

enum j10_jack { J10_NONE, J10_HEADPHONE, J10_HEADSET };

struct j10_sample {
	enum j10_jack jack;
	int key;
	bool armed;
	bool mic_pending;
	bool press_pending;
	int candidate;
};

static bool j10_powered(unsigned int con1, unsigned int bias)
{
	/* ACCDET_SW_EN and MICBIAS1 on, VREF=5, no high voltage override. */
	return (con1 & 1) && (bias & 0x3071) == 0x51;
}

static int j10_offset(unsigned int row109)
{
	int value = row109 & 0xff;

	/* Match the stock > 128 rule, including its unusual 0x80 case. */
	return (value > 128 ? value - 256 : value) >> 1;
}

static bool j10_thresholds(const unsigned int *limits)
{
	return limits[0] == 0 && limits[1] > 0 && limits[1] < limits[2] &&
	       limits[2] < limits[3] && limits[3] < 1800;
}

static bool j10_valid_adc(int mv, unsigned int adc5)
{
	/* Some vendor drivers convert timed-out data as if it were valid. */
	return mv >= 0 && (adc5 & 0x8000) &&
	       mv == (int)(((adc5 & 0xfff) * 1800) >> 12);
}

static int j10_button(int mv, int offset, const unsigned int *limits)
{
	unsigned int v;

	if (mv < 0 || mv >= 1800 || offset < -64 || offset > 64)
		return 0;
	v = mv < offset ? 0 : mv - offset;
	if (v < limits[1])
		return KEY_MEDIA;
	if (v < limits[2])
		return J10_PREVIOUS;
	if (v < limits[3])
		return J10_NEXT;
	return 0;
}

/* A confirmed analog route can work as output while the detector is off.
 * Re-arm only on an idle mic. Require two samples for a microphone or key
 * and never reinterpret a held button after a failed conversion.
 */
static void j10_step(struct j10_sample *s, bool routed, int ab, int key)
{
	if (!routed || ab == 3) {
		*s = (struct j10_sample){};
		return;
	}
	if (ab == 2) {
		/* Reserved AB must never invent an insertion or leave a key held. */
		*s = (struct j10_sample){ .jack = s->jack };
		return;
	}
	if (ab < 0 || ab > 3) {
		*s = (struct j10_sample){ .jack = J10_HEADPHONE };
		return;
	}
	if (ab == 1) {
		if (s->jack != J10_HEADSET && !s->mic_pending) {
			s->mic_pending = true;
			return;
		}
		*s = (struct j10_sample){ .jack = J10_HEADSET, .armed = true };
		return;
	}
	s->mic_pending = false;
	if (s->jack != J10_HEADSET) {
		s->jack = J10_HEADPHONE;
		return;
	}
	if (s->armed) {
		s->armed = false;
		s->press_pending = key != 0;
		s->candidate = key;
	} else if (s->press_pending) {
		s->press_pending = false;
		if (key == s->candidate)
			s->key = key;
		s->candidate = 0;
	}
}
#endif
