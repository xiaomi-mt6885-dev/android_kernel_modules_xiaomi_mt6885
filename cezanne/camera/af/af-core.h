/* SPDX-License-Identifier: GPL-2.0-only */
/* MT6885 main/sub2 VCM wire protocols from 4.14 lens common drivers. */
#ifndef J10_AF_CORE_H
#define J10_AF_CORE_H

#include <linux/types.h>
#include <linux/errno.h>
#include "fan53870-voltage.h"

#define AF_DAC_MAX 1023
#define AF_NEUTRAL 512
#define AF_ADDR (0x18 >> 1)

enum af_model { AF_UNSET, AF_9800, AF_9714 };

struct af_state {
	enum af_model model;
	bool sub2, powered, known;
	u16 inf, macro, pos;
};

struct af_transport {
	void *priv;
	int (*power)(void *);
	int (*send)(void *, const u8 *, unsigned int);
	void (*delay)(void *, unsigned int);
};

static inline int af_voltage(bool sub2, u32 before, u32 selector, u32 after)
{
	u32 id = sub2 ? 5 : 6;

	if (!(before & (1U << id)) || !(after & (1U << id)))
		return -EHOSTDOWN;
	if (!selector || selector > 255 || fan_voltage(id, selector) != 2804000)
		return -ERANGE;
	return 0;
}

static inline void af_disarm(struct af_state *af)
{
	af->powered = false;
	af->known = false;
	af->pos = 0;
}

static inline int af_arm(struct af_state *af, const struct af_transport *bus)
{
	int ret;

	af_disarm(af);
	ret = bus->power(bus->priv);
	if (ret)
		return ret;
	bus->delay(bus->priv, 5000);
	ret = bus->power(bus->priv);
	if (!ret)
		af->powered = true;
	return ret;
}

static inline int af_send(const struct af_transport *bus, const u8 *msg, unsigned int n)
{
	int ret = bus->power(bus->priv);

	if (ret)
		return ret;
	ret = bus->send(bus->priv, msg, n);
	if (ret < 0)
		return ret;
	if ((unsigned int)ret != n)
		return -EIO;
	return bus->power(bus->priv);
}

static inline int af_position(const struct af_state *af, const struct af_transport *bus, u16 p)
{
	u8 word[2] = { p >> 4, (p & 15) << 4 };
	u8 reg[3] = { 3, p >> 8, p & 255 };

	if (af->model == AF_9714 && !af->sub2)
		return af_send(bus, word, sizeof(word));
	return af_send(bus, reg, sizeof(reg));
}

static inline int af_setup(const struct af_state *af, const struct af_transport *bus)
{
	static const u8 dw9800[][2] = {
		{2, 1}, {2, 0}, {0xfe, 0xfe}, {2, 2}, {6, 0x80}, {7, 0x7f}, {0xfe, 0xfe},
	};
	static const u8 sub9714[][2] = {
		{0xed, 0xab}, {2, 1}, {2, 0}, {0xfe, 0xfe}, {3, 0},
		{4, 0xe2}, {0xfe, 0xfe}, {6, 0x84}, {7, 1}, {8, 0x20},
	};
	const u8 (*seq)[2];
	unsigned int i, count;
	int ret;

	if (af->model == AF_9800) {
		seq = dw9800;
		count = sizeof(dw9800) / sizeof(*seq);
	} else if (af->model == AF_9714 && af->sub2) {
		seq = sub9714;
		count = sizeof(sub9714) / sizeof(*seq);
	} else {
		return af->model == AF_9714 ? 0 : -ENODEV;
	}
	for (i = 0; i < count; ++i) {
		if (seq[i][0] == 0xfe) {
			bus->delay(bus->priv, af->model == AF_9800 ? 100 : 1000);
			continue;
		}
		ret = af_send(bus, seq[i], 2);
		if (ret)
			return ret;
	}
	return 0;
}

static inline int af_move(struct af_state *af, const struct af_transport *bus, unsigned long target)
{
	int ret;

	if (!af->powered)
		return -EHOSTDOWN;
	if (af->model != AF_9800 && af->model != AF_9714)
		return -ENODEV;
	if (target > AF_DAC_MAX || target < af->inf || target > af->macro)
		return -EINVAL;
	if (!af->known) {
		ret = af_setup(af, bus);
		if (ret)
			goto fail;
		/* Stock DW9800 prepositions at 512. An explicit first request
		 * for 512 must itself put a position on the wire.
		 */
		if (af->model == AF_9800 && target != AF_NEUTRAL) {
			ret = af_position(af, bus, AF_NEUTRAL);
			if (ret)
				goto fail;
		}
	}
	if (af->known && af->model == AF_9800 && af->sub2 && af->pos == target)
		ret = bus->power(bus->priv);
	else
		ret = af_position(af, bus, target);
	if (ret)
		goto fail;
	af->pos = target;
	af->known = true;
	return 0;
fail:
	af_disarm(af);
	return ret;
}

/* Explicit park only. Never called from a PM hook, close or driver removal. */
static inline int af_park(struct af_state *af, const struct af_transport *bus)
{
	static const u8 damp[] = {6, 0x83}, sleep[] = {2, 1};
	unsigned int p = af->pos;
	int ret = 0;

	if (!af->powered || !af->known)
		return -ENODATA;
	if (af->model == AF_9800) {
		while (p != AF_NEUTRAL) {
			unsigned int delta = p > AF_NEUTRAL ? p - AF_NEUTRAL : AF_NEUTRAL - p;
			unsigned int step = delta > 140 ? 140 : delta > 100 ? 100 :
					    delta > 60 ? 60 : delta > 20 ? 20 : delta;

			p = p > AF_NEUTRAL ? p - step : p + step;
			ret = af_position(af, bus, p);
			if (ret)
				break;
			bus->delay(bus->priv, 5000);
		}
	} else if (af->model == AF_9714 && af->sub2) {
		ret = af_send(bus, damp, 2);
		while (!ret && p) {
			p -= p >= 400 ? 200 : p >= 300 ? 100 : p >= 250 ? 50 :
			     p >= 210 ? 30 : p >= 150 ? 20 : p;
			ret = af_position(af, bus, p);
			if (!ret)
				bus->delay(bus->priv, 10000);
		}
		if (!ret)
			ret = af_send(bus, sleep, 2);
	} else if (af->model == AF_9714) {
		ret = af_position(af, bus, 0x80);
	} else {
		ret = -ENODEV;
	}
	af_disarm(af);
	return ret;
}

#endif
