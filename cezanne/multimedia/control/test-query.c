// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "query.h"

/* Compile separately against each real Xiaomi header. Their enums collide. */
#ifdef STOCK_ENC
#include "venc_ipi_msg.h"
typedef struct venc_ap_ipi_query_cap request;
typedef struct venc_vcu_ipi_query_cap_ack reply;
#define CMD AP_IPIMSG_ENC_QUERY_CAP
#define ACK VCU_IPIMSG_ENC_QUERY_CAP_ACK
#define CODEC J10_ENC
#define LIMIT MTK_MAX_ENC_CODECS_SUPPORT
_Static_assert(LIMIT == J10_VENC_COUNT, "ENC count");
#else
#include "vdec_ipi_msg.h"
typedef struct vdec_ap_ipi_query_cap request;
typedef struct vdec_vcu_ipi_query_cap_ack reply;
#define CMD AP_IPIMSG_DEC_QUERY_CAP
#define ACK VCU_IPIMSG_DEC_QUERY_CAP_ACK
#define CODEC J10_DEC
#define LIMIT MTK_MAX_DEC_CODECS_SUPPORT
_Static_assert(LIMIT == J10_VDEC_COUNT, "DEC count");
#endif

_Static_assert(sizeof(struct j10_query_req) == sizeof(request), "request");
_Static_assert(sizeof(struct j10_query_ack) == sizeof(reply), "reply");
_Static_assert(sizeof(struct j10_format) == sizeof(struct mtk_video_fmt), "format");
_Static_assert(sizeof(struct j10_framesize) == sizeof(struct mtk_codec_framesizes), "framesize");
_Static_assert(sizeof(struct j10_query) == 4620, "query ABI");
#define BASE 0xfff80000U
#define TAG 193U
#define FOURCC 0x34363248U

static void check(unsigned int table)
{
	struct j10_query q = { .codec = CODEC, .table = table };
	struct j10_ipi msg, obj = { 0 };
	struct j10_slot lane = { 0 };
	unsigned int stride = table ? sizeof(struct j10_framesize) : sizeof(struct j10_format);
	unsigned int size = stride * LIMIT, off = J10_DMEM_SIZE - size;
	unsigned char *mem = calloc(1, J10_DMEM_SIZE);
	struct mtk_video_fmt fmt = { FOURCC, CODEC, 1 };
	struct mtk_codec_framesizes fs = { FOURCC, 1, 2, { 32, 1920, 16, 64, 1088, 8 } };
	request req;
	reply rep = { 0 };

	assert(mem);
	assert(!j10_prepare_query(&msg, &q, TAG));
	assert(!j10_enqueue(&lane, &msg));
	assert(j10_lane(lane.msg.id) == CODEC);
	assert(lane.msg.len == sizeof(req));
	memcpy(&req, lane.msg.buf, sizeof(req));
	assert(req.msg_id == CMD);
	assert(req.id == (table ? GET_PARAM_CAPABILITY_FRAME_SIZES :
			  GET_PARAM_CAPABILITY_SUPPORTED_FORMATS));
	assert(req.ap_inst_addr == TAG && req.ap_data_addr != TAG);
	lane.state = J10_FETCHED;
	rep.msg_id = ACK;
	rep.ap_inst_addr = req.ap_inst_addr;
	rep.id = req.id;
	rep.ap_data_addr = req.ap_data_addr;
	rep.vcu_data_addr = BASE + off;
	obj.id = msg.id;
	obj.len = sizeof(rep);
	memcpy(obj.buf, &rep, sizeof(rep));
	assert(!j10_reply(&lane, &obj));

#define FINISH() j10_finish_query(&lane.msg, &q, TAG, mem, BASE, J10_DMEM_SIZE)
#define REJECT(member, value, err) do { \
	reply bad = rep; \
	bad.member = value; \
	memcpy(lane.msg.buf, &bad, sizeof(bad)); \
	assert(FINISH() == -(err) && !q.count); \
	memcpy(lane.msg.buf, &rep, sizeof(rep)); \
} while (0)

	assert(FINISH() == -ENODATA);
	for (unsigned int i = 0; i < LIMIT; i++)
		memcpy(mem + off + i * stride, table ? (void *)&fs : (void *)&fmt, stride);
	assert(!FINISH() && q.count == LIMIT);
	assert(!memcmp(q.sizes, mem + off, size));
	memset(mem + off + stride, 0, stride);
	assert(!FINISH() && q.count == 1);
	for (size_t i = stride; i < sizeof(q.sizes); i++)
		assert(!((unsigned char *)q.sizes)[i]);
	if (table) {
		assert(q.sizes[0].max_w == 1920 && q.sizes[0].step_h == 8);
		fs.stepwise.step_width = 0;
		memcpy(mem + off, &fs, stride);
		assert(FINISH() == -EBADMSG);
		fs.stepwise.step_width = 16;
		fs.stepwise.min_height = fs.stepwise.max_height + 1;
		memcpy(mem + off, &fs, stride);
		assert(FINISH() == -EBADMSG);
	} else {
		assert(q.formats[0].fourcc == FOURCC && q.formats[0].planes == 1);
		fmt.num_planes = 0;
		memcpy(mem + off, &fmt, stride);
		assert(FINISH() == -EBADMSG);
		fmt.num_planes = 3;
		fmt.type = 2;
		memcpy(mem + off, &fmt, stride);
		assert(!FINISH());
		fmt.type = !CODEC;
		memcpy(mem + off, &fmt, stride);
		assert(FINISH() == -EBADMSG);
	}
	REJECT(msg_id, 0, EPROTO);
	REJECT(ap_inst_addr, TAG + 1, EPROTO);
	REJECT(ap_data_addr, 0, EPROTO);
	REJECT(id, rep.id ^ 1U, EPROTO);
	REJECT(status, 1, EREMOTEIO);
	REJECT(vcu_data_addr, BASE - 4, ERANGE);
	REJECT(vcu_data_addr, BASE + 1, ERANGE);
	REJECT(vcu_data_addr, BASE + off + 4, ERANGE);
	assert(j10_finish_query(&lane.msg, &q, TAG, mem, BASE, size - 1) == -ERANGE);
	assert(j10_finish_query(&lane.msg, &q, TAG, NULL, BASE, size) == -ENXIO);
	assert(j10_finish_query(&lane.msg, &q, TAG + 1, mem, BASE, size) == -EPROTO);
	lane.msg.id = CODEC ? 1 : 14;
	assert(FINISH() == -EPROTO);
	lane.msg.id = msg.id;
	for (unsigned int n = 0; n <= sizeof(msg.buf); n++) {
		lane.msg.len = n;
		if (n != sizeof(reply))
			assert(FINISH() == -EPROTO);
	}
	free(mem);
}

int main(void)
{
	struct j10_ipi msg;
	struct j10_query q = { .codec = 2 };

	assert(j10_prepare_query(&msg, &q, TAG) == -EINVAL);
	q.codec = CODEC;
	q.table = 2;
	assert(j10_prepare_query(&msg, &q, TAG) == -EINVAL);
	assert(!j10_dmem_range(J10_DMEM_ALLOC, ~0ULL, J10_DMEM_SIZE));
	assert(!j10_dmem_range(J10_DMEM_COMMIT, BASE, J10_DMEM_SIZE));
	assert(j10_dmem_range(J10_DMEM_COMMIT, BASE + 1, J10_DMEM_SIZE) == -EINVAL);
	assert(j10_dmem_range(J10_DMEM_COMMIT, 0, 4096) == -EINVAL);
	assert(j10_dmem_range(J10_DMEM_ALLOC, 0, 0) == -EINVAL);
	assert(j10_dmem_range(J10_DMEM_ALLOC, BASE, J10_DMEM_SIZE + 1) == -EINVAL);
	assert(j10_dmem_range(0x200000000ULL, BASE, 4096) == -EINVAL);
	check(J10_FORMATS);
	check(J10_SIZES);
	printf("PASS stock %s QUERY_CAP op=%#x ACK=%#x limit=%u formats, sizes, malformed replies and DMEM bounds\n",
	       CODEC == J10_DEC ? "VDEC" : "VENC", CMD, ACK, LIMIT);
}
