/* SPDX-License-Identifier: GPL-2.0-only */
/* Native MT6885 camera ABI. Use only after a real MAIN identification. */
#ifndef J10_CAMERA_QUERY_H
#define J10_CAMERA_QUERY_H

struct j10_request {
	__u32 index, feature;
	__u64 payload, aux;
};

struct j10_driver_info {
	__u32 id;
	char name[32];
	__u32 reserved;
	__u64 init;
};

struct j10_exposure {
	__u32 min_gain, max_gain, min_iso, gain_step, gain_type;
	__u32 min_shutter, exp_step;
};

struct j10_mode {
	__u32 pclk, period, mipi, fps;
	unsigned char crop[32];
};

#ifndef J10_AUX
#include "data.h"
#endif

#define J10_FEATURE	_IOWR('i', 15, struct j10_request)
#define J10_GETINFO2	_IOWR('i', 65, struct j10_request)
#define J10_SET_DRIVER	3107
#define J10_CROP	3081
#define J10_FPS		3059
#define J10_MIPI	3111
#define J10_PCLK	3129
#define J10_PERIOD	3130
#define J10_GAIN_RANGE	3133
#define J10_BASE_GAIN	3134
#define J10_MIN_SHUTTER	3135

#ifndef DEVICE_TEST
static int j10_query_mode(__u32 feature, void __user *buf, __u32 len,
			  const struct j10_mode *modes, unsigned int count,
			  const struct j10_exposure *ae)
{
	const struct j10_mode *m;
	__u64 args[3] = {};
	__u64 value;

	switch (feature) {
	case J10_GAIN_RANGE:
	case J10_BASE_GAIN:
		if (len != sizeof(args))
			return -EINVAL;
		break;
	case J10_MIN_SHUTTER:
		/* Only IMX682 Sunny and OV02B1B Ofilm return exposure step. */
		if (len != sizeof(args) && (ae->exp_step || len != 16))
			return -EINVAL;
		break;
	case J10_FPS:
	case J10_MIPI:
	case J10_PCLK:
	case J10_PERIOD:
		if (len != 16 && len != 24)
			return -EINVAL;
		break;
	case J10_CROP:
		if (len != 16)
			return -EINVAL;
		break;
	default:
		return -EOPNOTSUPP;
	}
	if (copy_from_user(args, buf, len))
		return -EFAULT;
	/* This feature returns all three slots, without a scenario input. */
	if (feature == J10_BASE_GAIN) {
		args[0] = ae->min_iso;
		args[1] = ae->gain_step;
		args[2] = ae->gain_type;
		return copy_to_user(buf, args, sizeof(args)) ? -EFAULT : 0;
	}
	/* Refuse unused scenario slots before indexing any crop data. */
	if (args[0] >= count)
		return -EOPNOTSUPP;
	if (feature == J10_GAIN_RANGE || feature == J10_MIN_SHUTTER) {
		if (feature == J10_GAIN_RANGE) {
			args[1] = ae->min_gain;
			args[2] = ae->max_gain;
		} else {
			args[1] = ae->min_shutter;
			if (ae->exp_step)
				args[2] = ae->exp_step;
		}
		return copy_to_user(buf, args, len) ? -EFAULT : 0;
	}
	m = &modes[args[0]];
	switch (feature) {
	case J10_CROP:
		return copy_to_user(u64_to_user_ptr(args[1]), m->crop,
				    sizeof(m->crop)) ? -EFAULT : 0;
	case J10_FPS:
		value = m->fps;
		break;
	case J10_MIPI:
		value = m->mipi;
		break;
	case J10_PCLK:
		value = m->pclk;
		break;
	case J10_PERIOD:
		value = m->period;
		break;
	default:
		return -EOPNOTSUPP;
	}
	/* The 4.14 bridge puts scalar results in slot 1, not through a pointer. */
	return copy_to_user((__u64 __user *)buf + 1, &value, sizeof(value)) ? -EFAULT : 0;
}

#ifndef J10_AUX
static int j10_query(unsigned int cmd, void __user *arg, unsigned int id)
{
	struct j10_request q;
	void __user *payload, *aux;
	__u32 len;

	if (id != IMX682_ID)
		return -ENODEV;
	if (cmd != J10_FEATURE && cmd != J10_GETINFO2)
		return -ENOTTY;
	if (copy_from_user(&q, arg, sizeof(q)))
		return -EFAULT;
	if (q.index)
		return -ENODEV;
	payload = u64_to_user_ptr(q.payload);
	aux = u64_to_user_ptr(q.aux);
	if (!payload || !aux)
		return -EFAULT;
	if (cmd == J10_GETINFO2) {
		if (copy_to_user(payload, j10_info, sizeof(j10_info)) ||
		    copy_to_user(aux, j10_resolution, sizeof(j10_resolution)))
			return -EFAULT;
		return 0;
	}
	if (copy_from_user(&len, aux, sizeof(len)))
		return -EFAULT;
	if (q.feature == J10_SET_DRIVER) {
		const struct j10_driver_info info = {
			.id = id, .name = "imx682sunny_mipi_raw",
		};

		if (len != sizeof(info))
			return -EINVAL;
		return copy_to_user(payload, &info, sizeof(info)) ? -EFAULT : 0;
	}
	return j10_query_mode(q.feature, payload, len, j10_modes, ARRAY_SIZE(j10_modes),
			      &j10_ae);
}
#endif
#endif
#endif
