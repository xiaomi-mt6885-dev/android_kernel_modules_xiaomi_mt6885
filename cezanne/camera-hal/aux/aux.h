// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 camera slots 1-4. A sensor ID requires real, powered hardware. */
#ifndef J10_AUX_H
#define J10_AUX_H
#define J10_AUX
#include "j10-query.h"

struct aux_info {
	unsigned int id;
	char name[32];
	const unsigned char *info, *res;
	const struct j10_exposure *ae;
	const struct j10_mode *modes;
	unsigned int count;
};
#include "aux-data.h"

#ifndef DEVICE_TEST
struct aux_route {
	unsigned int bus, addr, id_reg, rst, mclk, tg_reg, shift;
	const char *node;
};

/* Stock 4.14 uses 8-bit write IDs. The 0x1a front placeholder is not its
 * active address. The J10 front driver selects 0xac and checks Sunny ID.
 */
static const struct aux_route routes[] = {
	[1] = { 4, 0x56, 0x0000, 131, 137, 0x100, 8, "/i2c4@11D02000/camera_sub@1a" },
	[2] = { 8, 0x3c, 0x0002, 143, 150, 0x060, 24, "/i2c8@11D04000/camera_main_two@78" },
	[3] = { 8, 0x2d, 0x0000, 130, 136, 0x070, 8, "/i2c8@11D04000/camera_sub_two@5a" },
	[4] = { 4, 0x20, 0x0716, 144, 151, 0x070, 0, "/i2c4@11D02000/camera_main_three@40" },
};

struct aux_bus;
static int aux_byte(struct aux_bus *bus, unsigned int addr, unsigned int reg,
		    unsigned int len, unsigned char *value);
static void aux_wait(void);

static int read_id(struct aux_bus *bus, unsigned int slot)
{
	const struct aux_route *r;
	unsigned char hi, lo, module, page;
	int ret;

	if (!slot || slot >= ARRAY_SIZE(routes))
		return -ENODEV;
	r = &routes[slot];
	if (slot == 2) {
		/* Do not change the OV02B1B's register page in a borrowed handoff. */
		ret = aux_byte(bus, r->addr, 0xfd, 1, &page);
		if (ret || page)
			return ret ?: -EAGAIN;
	}
	ret = aux_byte(bus, r->addr, r->id_reg, slot == 2 ? 1 : 2, &hi);
	if (ret)
		return ret;
	ret = aux_byte(bus, r->addr, r->id_reg + 1, slot == 2 ? 1 : 2, &lo);
	if (ret)
		return ret;
	if (slot == 1) {
		if (hi != 0x31 || lo != 0x42)
			return -ENODEV;
		aux_wait();
		ret = aux_byte(bus, 0x54, 1, 2, &module);
		if (ret || module != 1)
			return ret ?: -ENODEV;
		++lo;
	}
	return ((unsigned int)hi << 8 | lo) == aux_table[slot].id ? 0 : -ENODEV;
}

struct aux_session {
	unsigned int measured;
};

/* The handoff belongs to another power owner. Each new selection requires
 * a live measurement, including repeated requests on the same file.
 */
static int identify(unsigned int slot);

static int aux_select(struct aux_session *session, unsigned int slot)
{
	int ret;

	session->measured = 0;
	if (!slot || slot >= ARRAY_SIZE(aux_table))
		return -ENODEV;
	ret = identify(slot);
	if (!ret)
		session->measured = aux_table[slot].id;
	return ret;
}

static long aux_query(unsigned int cmd, const struct j10_request *q, unsigned int measured)
{
	const struct aux_info *desc;
	void __user *payload, *aux;
	__u32 len;

	if (cmd != J10_FEATURE && cmd != J10_GETINFO2)
		return -ENOTTY;
	if (!q->index || q->index >= ARRAY_SIZE(aux_table))
		return -ENODEV;
	desc = &aux_table[q->index];
	if (measured != desc->id)
		return -ENODEV;
	payload = u64_to_user_ptr(q->payload);
	aux = u64_to_user_ptr(q->aux);
	if (!payload || !aux)
		return -EFAULT;
	if (cmd == J10_GETINFO2) {
		if (copy_to_user(payload, desc->info, sizeof(aux1_info)) ||
		    copy_to_user(aux, desc->res, sizeof(aux1_res)))
			return -EFAULT;
		return 0;
	}
	if (copy_from_user(&len, aux, sizeof(len)))
		return -EFAULT;
	if (q->feature == J10_SET_DRIVER) {
		struct j10_driver_info result = { .id = measured };

		if (len != sizeof(result))
			return -EINVAL;
		memcpy(result.name, desc->name, sizeof(result.name));
		return copy_to_user(payload, &result, sizeof(result)) ? -EFAULT : 0;
	}
	return j10_query_mode(q->feature, payload, len, desc->modes, desc->count, desc->ae);
}
#endif
#endif
