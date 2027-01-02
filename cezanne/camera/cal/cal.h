// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 cam_cal/src/{mt6885,common/v2}, J10 EEPROM routes only. */
#ifndef J10_CAM_CAL_H
#define J10_CAM_CAL_H

#define J10_SENSOR_INFO _IOW('i', 10, __u32)
#define J10_CAL_SIZE 8192
#define J10_CAL_CHUNK 1024

struct j10_route {
	const char *name;
	unsigned int bus, addr, id;
};

static const struct j10_route j10_routes[] = {
	{ "camera_eeprom0", 2, 0x50, 0x0682 }, /* IMX682 Sunny */
	{ "camera_eeprom1", 4, 0x54, 0x3143 }, /* S5K3T2 Sunny */
	{ "camera_eeprom3", 8, 0x52, 0x559b }, /* S5K5E9 Sunny */
	{ "camera_eeprom4", 4, 0x51, 0x1337 }, /* HI1337 Sunny */
};

static inline const struct j10_route *j10_find(unsigned int bus, unsigned int addr)
{
	unsigned int i;

	for (i = 0; i < sizeof(j10_routes) / sizeof(j10_routes[0]); i++)
		if (j10_routes[i].bus == bus && j10_routes[i].addr == addr)
			return &j10_routes[i];
	return NULL;
}

/* Payload stays private to the caller until every transfer succeeds. */
static inline int j10_read_region(struct i2c_client *client, long long pos,
				  size_t size, unsigned char *buf)
{
	unsigned char sub[2];
	struct i2c_msg msgs[] = {
		{ .addr = client->addr, .len = 2, .buf = sub },
		{ .addr = client->addr, .flags = I2C_M_RD },
	};

	if (pos < 0 || pos > J10_CAL_SIZE || size > J10_CAL_SIZE - (size_t)pos)
		return -EINVAL;
	while (size) {
		int ret;

		sub[0] = pos >> 8;
		sub[1] = pos;
		msgs[1].buf = buf;
		msgs[1].len = size > J10_CAL_CHUNK ? J10_CAL_CHUNK : size;
		ret = i2c_transfer(client->adapter, msgs, 2);
		if (ret != 2)
			return ret < 0 ? ret : -EIO;
		pos += msgs[1].len;
		size -= msgs[1].len;
		buf += msgs[1].len;
	}
	return 0;
}
#endif
