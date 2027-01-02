// SPDX-License-Identifier: GPL-2.0-only
/* Host reference invokes the original 4.14 enum functions. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include "query.h"
#ifdef STOCK_ENC
#include "venc_ipi_msg.h"
#define CODEC J10_ENC
#define LIMIT MTK_MAX_ENC_CODECS_SUPPORT
#define sizes mtk_venc_framesizes
#else
#include "vdec_ipi_msg.h"
#define CODEC J10_DEC
#define LIMIT MTK_MAX_DEC_CODECS_SUPPORT
#define sizes mtk_vdec_framesizes
#endif
static struct mtk_video_fmt mtk_video_formats[LIMIT];
static struct mtk_codec_framesizes sizes[LIMIT];
#undef sizes
struct file;
struct mock_dev { unsigned int dec_capability; };
struct mtk_vcodec_ctx { struct mock_dev *dev; };
static struct mock_dev device;
static struct mtk_vcodec_ctx context = { &device };
#define fh_to_ctx(x) (&context)
#define mtk_v4l2_debug(...) ((void)0)
#define mtk_v4l2_err(...) abort()
#define vdec_if_get_param(...) (abort(), -EINVAL)
#define get_supported_framesizes(ctx) ((void)(ctx))
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "enum.inc"
#pragma GCC diagnostic pop

static int j10_vcu_caps(struct j10_run *run);
static int j10_vcu_query(struct j10_query *q);
#include "caps.h"
_Static_assert(sizeof(struct v4l2_fmtdesc) == 64, "format ioctl");
_Static_assert(sizeof(struct v4l2_frmsizeenum) == 44, "size ioctl");
_Static_assert(sizeof(struct mtk_video_fmt) == sizeof(struct j10_format), "format table");
_Static_assert(sizeof(struct mtk_codec_framesizes) == sizeof(struct j10_framesize), "size table");

#ifdef STOCK_ENC
#define frames mtk_venc_framesizes
#else
#define frames mtk_vdec_framesizes
#endif
static int caps_calls, queries, disconnected, changed, failure;
static struct j10_query query;
static int j10_vcu_caps(struct j10_run *run)
{
	if (disconnected)
		return -ENOTCONN;
	*run = (struct j10_run){ .signaled = 1, .dec_caps = device.dec_capability };
	if (++caps_calls == 2 && changed)
		run->dec_caps ^= 0x10;
	return 0;
}

/* Pass reference data through the actual VCU encoder and ACK parser. */
static int j10_vcu_query(struct j10_query *q)
{
	struct j10_ipi msg;
	struct j10_query_req req;
	struct j10_query_ack ack;
	const unsigned char *mem = q->table ? (void *)frames : (void *)mtk_video_formats;
	unsigned int bytes = q->table ? sizeof(frames) : sizeof(mtk_video_formats);

	queries++;
	assert(q->codec == CODEC && !j10_prepare_query(&msg, q, 42));
	assert(msg.id == (CODEC == J10_ENC ? 14 : 1));
	memcpy(&req, msg.buf, sizeof(req));
	assert(req.id == (q->table ? GET_PARAM_CAPABILITY_FRAME_SIZES :
				      GET_PARAM_CAPABILITY_SUPPORTED_FORMATS));
	if (failure)
		return failure;
	ack = (struct j10_query_ack){ .op = req.op + 0x1000, .instance = req.instance,
		.id = req.id, .output = req.output, .addr = 0x1000 };
	msg.len = sizeof(ack);
	memcpy(msg.buf, &ack, sizeof(ack));
	return j10_finish_query(&msg, q, 42, mem, 0x1000, bytes);
}

static int call(unsigned int cmd, union j10_request *r)
{
	caps_calls = 0;
	return codec_query(CODEC, cmd, r, &query);
}

static void compare(int count)
{
	unsigned int i;
	int output, ret;

	memset(mtk_video_formats, 0, sizeof(mtk_video_formats));
	memset(frames, 0, sizeof(frames));
	for (int n = 0; n < count; n++) {
		mtk_video_formats[n] = (struct mtk_video_fmt){ 0x34363248U + n,
			n % 3 ? CODEC : MTK_FMT_FRAME, 1 + n % 3 };
		frames[n] = (struct mtk_codec_framesizes){ 0x34363248U + n,
			n + 1, n + 2, { 16, 1920, 8, 32, 1088, 16 } };
	}
	for (output = 0; output <= 1; output++) {
		for (i = 0; i <= LIMIT; i++) {
			union j10_request r = { .fmt = { .index = i, .type = output ?
				V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE } };
			struct v4l2_fmtdesc original = r.fmt;

#ifdef STOCK_ENC
			ret = vidioc_enum_fmt(&original, output);
#else
			ret = vidioc_enum_fmt(&context, &original, output);
#endif
			assert(ret == call(VIDIOC_ENUM_FMT, &r));
			assert(!memcmp(&r.fmt, &original, sizeof(original)));
		}
	}
	for (i = 0; i <= LIMIT; i++) {
		union j10_request r = { .size = { .pixel_format = 0x34363248U + i } };
		struct v4l2_frmsizeenum original = r.size;

		ret = vidioc_enum_framesizes(NULL, NULL, &original);
		assert(ret == call(VIDIOC_ENUM_FRAMESIZES, &r));
		assert(!memcmp(&r.size, &original, sizeof(original)));
	}
}

int main(void)
{
	union j10_request req = {};
	int current;

	for (int cap = 0; cap <= 16; cap += 16) {
		device.dec_capability = cap;
		compare(1);
		compare(5);
		compare(LIMIT);
	}
	current = queries;
	assert(call(VIDIOC_STREAMON, &req) == -ENOTTY);
	assert(call(VIDIOC_ENUM_FMT, &req) == -EINVAL);
	assert(call(VIDIOC_ENUM_FRAMESIZES, &req) == -EINVAL);
	req.size.pixel_format = frames[0].fourcc;
	req.size.index = 1;
	assert(call(VIDIOC_ENUM_FRAMESIZES, &req) == -EINVAL);
	req.size.index = 0;
	disconnected = 1;
	assert(call(VIDIOC_ENUM_FRAMESIZES, &req) == -ENOTCONN && current == queries);
	disconnected = 0;
	failure = -ETIMEDOUT;
	assert(call(VIDIOC_ENUM_FRAMESIZES, &req) == -ETIMEDOUT);
	failure = 0;
	changed = 1;
	assert(call(VIDIOC_ENUM_FRAMESIZES, &req) == -EAGAIN);
	changed = 0;
	frames[0].stepwise.step_width = 0;
	assert(call(VIDIOC_ENUM_FRAMESIZES, &req) == -EBADMSG);
	mtk_video_formats[0].num_planes = 4;
	req.fmt.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	assert(call(VIDIOC_ENUM_FMT, &req) == -EBADMSG);
	printf("PASS V%s %d stock enum comparisons, VCU requests and failure paths\n",
	       CODEC == J10_DEC ? "DEC" : "ENC", 18 * (LIMIT + 1));
}
