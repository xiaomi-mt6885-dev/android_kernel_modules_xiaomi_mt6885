// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <linux/i2c.h>
#include <sys/ioctl.h>

struct i2c_client { void *adapter; unsigned short addr; };
static int i2c_transfer(void *, struct i2c_msg *, int);
#include "cal.h"

static unsigned int addr, expected, calls, fail_at;
static int fault;

static int i2c_transfer(void *adapter, struct i2c_msg *msg, int n)
{
	assert(adapter == &calls && n == 2);
	assert(msg[0].addr == addr && msg[1].addr == addr);
	assert(!msg[0].flags && msg[0].len == 2 && msg[1].flags == I2C_M_RD);
	assert(msg[1].len > 0 && msg[1].len <= 1024);
	assert((unsigned int)(msg[0].buf[0] * 256 + msg[0].buf[1]) == expected);
	assert(expected + msg[1].len <= 8192);
	if (++calls == fail_at)
		return fault;
	for (unsigned int i = 0; i < msg[1].len; ++i)
		msg[1].buf[i] = expected++;
	return 2;
}

int main(void)
{
	struct i2c_client client = { .adapter = &calls };
	unsigned char buf[8192];
	unsigned int n = 0;
	int faults[] = {0, 1, -ENXIO, -ETIMEDOUT};

	assert(J10_SENSOR_INFO == 0x4004690a);
	for (unsigned int bus = 0; bus < 16; ++bus)
		for (addr = 0; addr < 128; ++addr) {
			const struct j10_route *r = j10_find(bus, addr);

			if (!r)
				continue;
			n++;
			client.addr = addr;
			calls = fail_at = 0;
			assert(j10_read_region(&client, -1, 1, buf) == -EINVAL);
			assert(j10_read_region(&client, 8192, 1, buf) == -EINVAL);
			assert(j10_read_region(&client, 8192, 0, buf) == 0);
			assert(j10_read_region(&client, 1LL << 42, 1, buf) == -EINVAL);
			assert(j10_read_region(&client, 1, SIZE_MAX, buf) == -EINVAL);
			assert(calls == 0);
			for (unsigned int p = 0; p < 8192; p += 127) {
				expected = p;
				assert(j10_read_region(&client, p, 8192 - p, buf) == 0);
				for (unsigned int i = p; i < 8192; ++i)
					assert(buf[i - p] == (unsigned char)i);
			}
			for (fail_at = 1; fail_at <= 8; ++fail_at) {
				for (unsigned int f = 0; f < 4; ++f) {
					fault = faults[f];
					calls = expected = 0;
					assert(j10_read_region(&client, 0, 8192, buf) ==
					       (fault < 0 ? fault : -EIO));
					assert(calls == fail_at && client.addr == addr);
				}
			}
			printf("%s bus %u addr %02x sensor %04x PASS\n",
			       r->name, r->bus, r->addr, r->id);
		}
	assert(n == 4);
}
