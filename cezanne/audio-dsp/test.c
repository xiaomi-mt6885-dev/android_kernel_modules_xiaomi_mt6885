// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define __iomem
#define BIT(n) (1U << (n))
#define ALIGN(x, a) (((x) + (a) - 1) & ~((a) - 1))
#define DEFINE_MUTEX(x) int x
#define mutex_lock(x) assert(!(*(x))++)
#define mutex_unlock(x) assert(!(--(*(x))))
#define EXPORT_SYMBOL_GPL(x)
#define wmb() ((void)0)
static u32 readl(const void *addr)
{
	u32 value;

	memcpy(&value, addr, sizeof(value));
	return value;
}
static void writel(u32 val, void *addr)
{
	memcpy(addr, &val, sizeof(val));
}
#define writel_relaxed writel
#include "j10-audio-wire.h"
#include "mock-io.inc"

static uint32_t buf[5][64], status[5], cmd[5];

static void init(void)
{
	for (int i = 0; i < 5; i++) {
		struct j10_box *b = i == 4 ? &vow : &boxes[i];

		b->data = buf[i];
		b->status = &status[i];
		b->set = &cmd[i];
	}
}

static void test_adsp(void)
{
	struct j10_audio_msg q = { .magic = 0x8888, .layers = 0x21, .id = 0x81 };
	struct j10_audio_msg out;
	int routed[2] = {};
	int n = 0;

	for (int scene = 0; scene < 256; scene++) {
		q.scene = scene;
		q.type = 0;
		int core = j10_audio_route(q.scene);

		if (core < 0) {
			assert(j10_adsp_audio_send(&q, 16) == -EOPNOTSUPP);
			continue;
		}
		assert(core < 2);
		routed[core]++;
		for (u32 len = 16; len <= 240; len++) {
			u32 tx = core * 2, rx = tx + 1;
			struct j10_ipi_frame frame;

			q.param1 = len - 16;
			q.type = len > 16;
			memset(q.payload, 0x5a, sizeof(q.payload));
			cmd[tx] = 0;
			status[tx] = 1;
			assert(j10_adsp_audio_send(&q, len) == -EBUSY && !cmd[tx]);
			status[tx] = 0;
			assert(!j10_adsp_audio_send(&q, len) && cmd[tx] == 1);
			memcpy(&frame, buf[tx], sizeof(frame));
			assert(frame.ipi == 9 && frame.len == len);
			assert(frame.options == 0xffff0000 && frame.reserved == 0xdeadbeef);
			assert(!memcmp(&frame.msg, &q, len));
			for (u32 j = len; j < ALIGN(len, 4U); j++)
				assert(!frame.msg.payload[j - 16]);
			frame.msg.layers = 0x12;
			memcpy(buf[rx], &frame, sizeof(frame));
			status[rx] = 1;
			assert(j10_adsp_audio_receive(core, &out) == (int)len);
			assert(!memcmp(&out, &frame.msg, len));
			for (u32 j = len; j < 240; j++)
				assert(!out.payload[j - 16]);
			assert(status[rx] == 1); /* Only IRQ owner may acknowledge. */
			n++;
		}
	}
	assert(routed[0] == 11 && routed[1] == 8);
	assert(j10_audio_route(TASK_SCENE_PRIMARY) == 0);
	assert(j10_audio_route(TASK_SCENE_RECORD) == 1);
	assert(j10_audio_route(TASK_SCENE_VOW) == -EOPNOTSUPP);
	assert(j10_adsp_audio_receive(2, &out) == -EINVAL);
	status[1] = 0;
	assert(j10_adsp_audio_receive(0, &out) == -EAGAIN);
	status[1] = 1;
	buf[1][0] = 13;
	assert(j10_adsp_audio_receive(0, &out) == -ENOMSG);
	buf[1][0] = 9;
	buf[1][1] = UINT32_MAX;
	assert(j10_adsp_audio_receive(0, &out) == -EMSGSIZE);
	assert(j10_adsp_audio_send(&q, 241) == -EMSGSIZE);
	q.scene = TASK_SCENE_PRIMARY;
	q.type = 2;
	assert(j10_adsp_audio_send(&q, 16) == -EOPNOTSUPP);
	q.type = 1;
	q.param1 = 0;
	assert(j10_adsp_audio_send(&q, 16) == -EMSGSIZE);
	q.type = 0;
	q.magic = 1;
	assert(j10_adsp_audio_send(&q, 16) == -EPROTO);
	printf("ADSP %d round trips on both cores, 256 scene values\n", n);
}

static void test_vow(void)
{
	struct vow_ipi_ack_info ack;
	struct vow_ipi_receive_info rx;
	u32 payload[7] = {1, 2, 3, 4, 5, 6, 7};

	assert(J10_VOW_ACK_SLOT == 5 && J10_VOW_RX_SLOT == 6);
	assert(!j10_vow_send(3, payload, 7, true));
	assert(cmd[4] == 1 && buf[4][0] == 0x103 && buf[4][1] == 7);
	assert(!memcmp(&buf[4][2], payload, sizeof(payload)));
	assert(j10_vow_send(3, payload, 7, true) == -EBUSY);
	cmd[4] = 0;
	assert(j10_vow_send(3, payload, 8, true) == -EMSGSIZE);
	assert(j10_vow_send(3, NULL, 1, true) == -EINVAL);
	assert(j10_vow_receive(&ack, &rx) == -EAGAIN);
	status[4] = BIT(5) | BIT(6);
	assert(j10_vow_receive(&ack, &rx) == -EPROTO);
	buf[4][10] = 0x203;
	buf[4][11] = 123;
	buf[4][12] = 17;
	buf[4][13] = 25;
	assert(j10_vow_receive(&ack, &rx) == -EMSGSIZE);
	buf[4][13] = 24;
	buf[4][37] = 0x1234;
	assert(j10_vow_receive(&ack, &rx) == 0x60);
	assert(ack.msg_id == 3 && ack.msg_need_ack == 2 && ack.msg_data == 123);
	assert(rx.msg_id == 17 && rx.msg_data[23] == 0x1234);
	assert(status[4] == 0x60);
	puts("SCP VOW v02 TX, ACK, simultaneous event and bounds passed");
}

int main(void)
{
	init();
	test_adsp();
	test_vow();
	return 0;
}
