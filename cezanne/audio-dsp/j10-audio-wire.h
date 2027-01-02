/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_AUDIO_WIRE_H
#define J10_AUDIO_WIRE_H

#include "audio_task.h"
#include "vow_hw.h"
#include "scp_mbox_layout.h"

/* 4.14 audio_messenger_ipi.h, MT6885 audio_ipi_platform.c. Little endian. */
struct j10_audio_msg {
	u16 magic;
	u8 scene, layers;
	u8 type, ack;
	u16 id;
	u32 param1, param2;
	u8 payload[224];
};

struct j10_ipi_frame {
	u32 ipi, len, options, reserved;
	struct j10_audio_msg msg;
};

static inline int j10_audio_route(u8 scene)
{
	switch (scene) {
	case TASK_SCENE_PLAYBACK_MP3:
	case TASK_SCENE_PRIMARY:
	case TASK_SCENE_DEEPBUFFER:
	case TASK_SCENE_AUDPLAYBACK:
	case TASK_SCENE_A2DP:
	case TASK_SCENE_DATAPROVIDER:
	case TASK_SCENE_AUD_DAEMON_A:
	case TASK_SCENE_AUDIO_CONTROLLER_HIFI3_A:
	case TASK_SCENE_CALL_FINAL:
	case TASK_SCENE_MUSIC:
	case TASK_SCENE_FAST:
		return 0;
	case TASK_SCENE_PHONE_CALL:
	case TASK_SCENE_RECORD:
	case TASK_SCENE_VOIP:
	case TASK_SCENE_CAPTURE_UL1:
	case TASK_SCENE_AUD_DAEMON_B:
	case TASK_SCENE_AUDIO_CONTROLLER_HIFI3_B:
	case TASK_SCENE_KTV:
	case TASK_SCENE_CAPTURE_RAW:
		return 1;
	default:
		return -EOPNOTSUPP;
	}
}

static inline int j10_audio_check(const struct j10_audio_msg *msg, u32 len, bool tx)
{
	if (len < 16 || len > sizeof(*msg))
		return -EMSGSIZE;
	if (msg->magic != 0x8888 || (msg->ack > 3 && msg->ack != 8))
		return -EPROTO;
	if (tx ? (msg->layers != 0x20 && msg->layers != 0x21) :
		 (msg->layers != 0x02 && msg->layers != 0x12))
		return -EPROTO;
	if (msg->type > 1)
		return -EOPNOTSUPP; /* DMA needs independent area ownership and bounds. */
	if ((!msg->type && len != 16) || (msg->type && (!msg->param1 || len - 16 != msg->param1)))
		return -EMSGSIZE;
	return j10_audio_route(msg->scene);
}

static inline int j10_audio_pack(struct j10_ipi_frame *frame,
				  const struct j10_audio_msg *msg, u32 len)
{
	int core = j10_audio_check(msg, len, true);

	if (core < 0)
		return core;
	memset(frame, 0, sizeof(*frame));
	frame->ipi = 9; /* ADSP_IPI_AUDIO */
	frame->len = len;
	frame->options = 0xffff0000;
	frame->reserved = 0xdeadbeef;
	memcpy(&frame->msg, msg, len);
	return core;
}

static inline int j10_vow_pack(struct vow_ipi_send_info *msg, u8 id,
				const u32 *payload, size_t words, bool ack)
{
	if (words > VOW_IPI_SEND_BUFFER_LENGTH)
		return -EMSGSIZE;
	if (words && !payload)
		return -EINVAL;
	memset(msg, 0, sizeof(*msg));
	msg->msg_id = id;
	msg->msg_need_ack = ack ? VOW_IPI_NEED_ACK : VOW_IPI_BYPASS_ACK;
	msg->msg_length = words;
	if (words)
		memcpy(msg->payload, payload, words * sizeof(*payload));
	return 0;
}

/* scp/v02/scp_wrapper_ipi.c packs 32-bit words into 64-bit mailbox slots. */
#define J10_VOW_ACK_SLOT ((PIN_OUT_SIZE_AUDIO_VOW_1 + 1) / 2)
#define J10_VOW_RX_SLOT (J10_VOW_ACK_SLOT + (PIN_IN_SIZE_AUDIO_VOW_ACK_1 + 1) / 2)
#endif
