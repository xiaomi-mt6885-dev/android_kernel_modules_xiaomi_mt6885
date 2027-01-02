/* SPDX-License-Identifier: GPL-2.0-only */
/* MT6885 VDEC/VENC QUERY_CAP layout, see stock {vdec,venc}_ipi_msg.h. */
#ifndef J10_VCU_QUERY_H
#define J10_VCU_QUERY_H
#include "vcu.h"

#define J10_DMEM_SIZE		0x80000U
#define J10_DMEM_ALLOC		0x80000000ULL
#define J10_DMEM_COMMIT		0x88000000ULL
#define J10_VDEC_COUNT		128U
#define J10_VENC_COUNT		64U

struct j10_query_req {
	__u32 op, id;
	__u64 instance, output;
};

struct j10_query_ack {
	__u32 op;
	__s32 status;
	__u64 instance;
	__u32 id, pad;
	__u64 output;
	__u32 addr, tail;
};

struct j10_format {
	__u32 fourcc, type, planes;
};

struct j10_framesize {
	__u32 fourcc, profile, level;
	__u32 min_w, max_w, step_w, min_h, max_h, step_h;
};

enum { J10_DEC, J10_ENC };
enum { J10_FORMATS, J10_SIZES };

struct j10_query {
	__u32 codec, table, count;
	union {
		struct j10_format formats[J10_VDEC_COUNT];
		struct j10_framesize sizes[J10_VDEC_COUNT];
	};
};

#define J10_VCU_QUERY _IOWR('J', 23, struct j10_query)

static inline int j10_dmem_range(__u64 offset, __u64 base, __u64 len)
{
	if (!len || len > J10_DMEM_SIZE)
		return -EINVAL;
	if (offset == J10_DMEM_ALLOC)
		return 0;
	/* The stock daemon returns 32-bit virtual addresses. */
	if (offset != J10_DMEM_COMMIT || !base || base > (1ULL << 32) - len)
		return -EINVAL;
	return 0;
}

static inline int j10_prepare_query(struct j10_ipi *msg, const struct j10_query *q,
				    __u32 tag)
{
	struct j10_query_req req;

	if (q->codec > J10_ENC || q->table > J10_SIZES || !tag)
		return -EINVAL;
	req.op = q->codec == J10_DEC ? 0xa006 : 0xc004;
	req.id = q->table + (q->codec == J10_DEC ? 8 : 0);
	/* Only echo tokens cross the daemon ABI. Never expose AP pointers. */
	req.instance = tag;
	req.output = tag ^ 0x80000000U;
	memset(msg, 0, sizeof(*msg));
	msg->id = q->codec == J10_DEC ? 1 : 14;
	msg->len = sizeof(req);
	memcpy(msg->buf, &req, sizeof(req));
	return 0;
}

static inline int j10_finish_query(const struct j10_ipi *msg, struct j10_query *q,
				  __u32 tag, const __u8 *dmem, __u32 base,
				  __u32 length)
{
	struct j10_query_ack ack;
	unsigned int limit, stride, bytes, off, n;
	int enc = q->codec == J10_ENC;

	if (q->codec > J10_ENC || q->table > J10_SIZES || !tag)
		return -EINVAL;
	q->count = 0;
	if (!dmem || j10_dmem_range(J10_DMEM_COMMIT, base, length))
		return -ENXIO;
	if (msg->id != (enc ? 14 : 1) || msg->len != sizeof(ack))
		return -EPROTO;
	memcpy(&ack, msg->buf, sizeof(ack));
	if (ack.op != (enc ? 0xd004 : 0xb006) ||
	    ack.id != q->table + (enc ? 0 : 8) ||
	    ack.instance != tag || ack.output != (tag ^ 0x80000000U))
		return -EPROTO;
	if (ack.status)
		return -EREMOTEIO;
	limit = enc ? J10_VENC_COUNT : J10_VDEC_COUNT;
	stride = q->table == J10_FORMATS ? sizeof(q->formats[0]) : sizeof(q->sizes[0]);
	bytes = stride * limit;
	if (ack.addr < base || (ack.addr & 3) || bytes > length ||
	    ack.addr - base > length - bytes)
		return -ERANGE;
	off = ack.addr - base;

	/* Snapshot before validation. The daemon can change the shared bytes. */
	memcpy(q->sizes, dmem + off, bytes);
	for (n = 0; n < limit; n++) {
		if (q->table == J10_FORMATS) {
			const struct j10_format *f = &q->formats[n];

			if (!f->fourcc)
				break;
			if ((f->type != q->codec && f->type != 2) ||
			    !f->planes || f->planes > 3)
				return -EBADMSG;
		} else {
			const struct j10_framesize *s = &q->sizes[n];

			if (!s->fourcc)
				break;
			if (!s->min_w || !s->min_h || !s->step_w || !s->step_h ||
			    s->min_w > s->max_w || s->min_h > s->max_h)
				return -EBADMSG;
		}
	}
	memset((__u8 *)q->sizes + n * stride, 0, sizeof(q->sizes) - n * stride);
	q->count = n;
	return n ? 0 : -ENODATA;
}

#ifdef __KERNEL__
int j10_vcu_query(struct j10_query *query);
#endif
#endif
