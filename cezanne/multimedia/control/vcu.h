/* SPDX-License-Identifier: GPL-2.0-only */
/* MT6885 vpud A12 IPI transport, derived from stock mtk_vcu_controls.h. */
#ifndef J10_VCU_H
#define J10_VCU_H
#include <linux/types.h>
#include <linux/ioctl.h>
#ifdef __KERNEL__
#include <linux/errno.h>
#include <linux/string.h>
#else
#include <errno.h>
#include <string.h>
#endif

struct j10_ipi {
	__s32 id;
	__u32 len;
	__u8 buf[80];
};

struct j10_run {
	__u32 signaled;
	__u8 version[16];
	__u32 dec_caps, enc_caps;
};

#define J10_VCU_SET _IOW('v', 0, struct j10_ipi)
#define J10_VCU_GET _IOWR('v', 10, struct j10_ipi)
/* Private test command. Same queue and deadlines as in-kernel callers. */
#define J10_VCU_XFER _IOWR('J', 21, struct j10_ipi)
#define J10_VCU_RUN _IOR('J', 22, struct j10_run)

enum j10_state { J10_EMPTY, J10_SENT, J10_FETCHING, J10_FETCHED, J10_ACK };
struct j10_slot {
	enum j10_state state;
	struct j10_ipi msg;
};

static inline int j10_lane(int id)
{
	/* IPI_VDEC_COMMON..AV1, IPI_VENC_COMMON..H263. MDP/camd separate. */
	return id < 1 || id > 21 ? -EINVAL : id >= 14;
}

static inline int j10_enqueue(struct j10_slot *slot, const struct j10_ipi *req)
{
	if (j10_lane(req->id) < 0 || !req->len || req->len > sizeof(req->buf))
		return -EINVAL;
	if (slot->state != J10_EMPTY)
		return -EBUSY;
	slot->msg = *req;
	memset(slot->msg.buf + req->len, 0, sizeof(req->buf) - req->len);
	slot->state = J10_SENT;
	return 0;
}

static inline int j10_reply(struct j10_slot *slot, const struct j10_ipi *reply)
{
	if (slot->state != J10_FETCHED || slot->msg.id != reply->id)
		return -EPROTO;
	if (!reply->len || reply->len > sizeof(reply->buf))
		return -EINVAL;
	slot->msg = *reply;
	memset(slot->msg.buf + reply->len, 0, sizeof(reply->buf) - reply->len);
	slot->state = J10_ACK;
	return 0;
}

#ifdef __KERNEL__
/* On success the request is replaced with an untrusted daemon reply. */
int j10_vcu_xfer(struct j10_ipi *msg);
int j10_vcu_caps(struct j10_run *run);
#endif
#endif
