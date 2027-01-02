/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_TOUCH_MODES_H
#define J10_TOUCH_MODES_H

/* MT6885 4.14 xiaomi_touch.h and GT9896/goodix_ts_core.c */
enum j10_mode {
	J10_GAME = 0, J10_ACTIVE = 1, J10_UP = 2, J10_TOLERANCE = 3,
	J10_EDGE = 7, J10_ORIENTATION = 8, J10_FOD = 10,
};
enum j10_request {
	J10_SET = 0, J10_CURRENT, J10_DEFAULT, J10_MIN, J10_MAX,
	J10_ALL, J10_RESET,
};
struct j10_modes {
	int value[J10_FOD + 1];
};

static inline void j10_defaults(struct j10_modes *m)
{
	*m = (struct j10_modes){ .value = { [J10_EDGE] = 2, [J10_FOD] = -1 } };
}

static inline bool j10_fod_enabled(int mode)
{
	return mode > 0 && mode != 100;
}

static inline bool j10_fod_down(int mode, unsigned char status, int contacts)
{
	return contacts > 0 && (status & 0x88) == 0x88 && j10_fod_enabled(mode);
}

static inline void j10_command(const struct j10_modes *m, unsigned char packet[7])
{
	const int *v = m->value;
	unsigned int rotation = v[J10_ORIENTATION] == 1 ? 1 :
				v[J10_ORIENTATION] == 3 ? 2 : 0;
	unsigned int sum;

	packet[0] = 0x41;
	packet[1] = 0x60;
	packet[2] = 0x0e;
	packet[3] = v[J10_UP] | ((3 - v[J10_TOLERANCE]) << 2) |
		    (v[J10_EDGE] << 4) | (rotation << 6);
	packet[4] = v[J10_GAME];
	sum = packet[2] + packet[3] + packet[4];
	packet[5] = sum >> 8;
	packet[6] = sum;
}

/* Plan a change without publishing it. Only commit after an exact transfer. */
static inline int j10_mode_request(struct j10_modes *m, unsigned int cmd, int *words,
				   int (*send)(void *, const unsigned char *), void *ctx)
{
	struct j10_modes def, next = *m;
	int mode = words[0], val = words[1], min = 0, max, ret;
	unsigned char packet[7];

	switch (mode) {
	case J10_GAME:
	case J10_ACTIVE:
		max = 1;
		break;
	case J10_UP:
	case J10_TOLERANCE:
	case J10_EDGE:
	case J10_ORIENTATION:
		max = 3;
		break;
	case J10_FOD:
		/* The vendor service uses -1 for inactive and 100 for cleared. */
		min = -1;
		max = 100;
		break;
	default:
		return mode < 0 || mode >= 20 ? -EINVAL : -EOPNOTSUPP;
	}
	j10_defaults(&def);
	switch (cmd) {
	case J10_CURRENT:
		words[0] = m->value[mode];
		return 0;
	case J10_DEFAULT:
		words[0] = def.value[mode];
		return 0;
	case J10_MIN:
		words[0] = min;
		return 0;
	case J10_MAX:
		words[0] = max;
		return 0;
	case J10_ALL:
		words[0] = m->value[mode];
		words[1] = def.value[mode];
		words[2] = min;
		words[3] = max;
		return 0;
	case J10_SET:
		if (mode == J10_FOD && (val < min || val > max))
			return -ERANGE;
		next.value[mode] = val < min ? min : val > max ? max : val;
		break;
	case J10_RESET:
		if (mode == J10_GAME) {
			next = def;
			next.value[J10_ORIENTATION] = m->value[J10_ORIENTATION];
			/* A game reset does not disable an active panel event listener. */
			next.value[J10_FOD] = m->value[J10_FOD];
		} else {
			next.value[mode] = def.value[mode];
		}
		break;
	default:
		return -ENOTTY;
	}

	/* Active mode has no hardware bit on Yellowstone. FOD gates input only. */
	if (mode != J10_ACTIVE && mode != J10_FOD) {
		j10_command(&next, packet);
		ret = send(ctx, packet);
		if (ret != 7)
			return ret < 0 ? ret : -EIO;
	}
	*m = next;
	words[0] = 0;
	return 0;
}
#endif
