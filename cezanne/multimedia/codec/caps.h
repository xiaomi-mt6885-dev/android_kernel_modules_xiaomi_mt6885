/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_CODEC_CAPS_H
#define J10_CODEC_CAPS_H
#include <linux/videodev2.h>
#include "query.h"

union j10_request {
	struct v4l2_fmtdesc fmt;
	struct v4l2_frmsizeenum size;
};

static int enumerate_format(const struct j10_query *q, struct v4l2_fmtdesc *f)
{
	bool output = f->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	bool coded = q->codec == J10_DEC ? output : !output;
	unsigned int i, index = 0;

	for (i = 0; i < q->count; i++) {
		const struct j10_format *fmt = &q->formats[i];

		if (fmt->type != (coded ? q->codec : 2) || index++ != f->index)
			continue;
		f->pixelformat = fmt->fourcc;
		/* Preserve the 4.14 decoder's unusual flag on the frame queue. */
		f->flags = q->codec == J10_DEC && !coded ? V4L2_FMT_FLAG_COMPRESSED : 0;
		memset(f->description, 0, sizeof(f->description));
		f->mbus_code = 0;
		memset(f->reserved, 0, sizeof(f->reserved));
		return 0;
	}
	return -EINVAL;
}

static int enumerate_size(const struct j10_query *q, struct v4l2_frmsizeenum *f, __u32 caps)
{
	unsigned int i;

	for (i = 0; i < q->count; i++) {
		const struct j10_framesize *s = &q->sizes[i];

		if (s->fourcc != f->pixel_format)
			continue;
		f->type = V4L2_FRMSIZE_TYPE_STEPWISE;
		f->reserved[0] = s->profile;
		f->reserved[1] = s->level;
		f->stepwise = (struct v4l2_frmsize_stepwise) {
			.min_width = s->min_w, .max_width = s->max_w, .step_width = s->step_w,
			.min_height = s->min_h, .max_height = s->max_h, .step_height = s->step_h,
		};
		if (q->codec == J10_DEC && !(caps & 0x10)) {
			if (s->min_w > 4096 || s->min_h > 2304)
				return -EBADMSG;
			f->stepwise.max_width = 4096;
			f->stepwise.max_height = 2304;
		}
		return 0;
	}
	return -EINVAL;
}

/* Caller owns one fresh heap query per ioctl. Do not cache daemon data. */
static int codec_query(unsigned int codec, unsigned int cmd, union j10_request *req,
		       struct j10_query *q)
{
	struct j10_run before, after;
	unsigned int limit = codec == J10_DEC ? J10_VDEC_COUNT : J10_VENC_COUNT;
	int ret;

	if (codec > J10_ENC)
		return -EINVAL;
	if (cmd == VIDIOC_ENUM_FMT) {
		if ((req->fmt.type != V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE &&
		     req->fmt.type != V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) ||
		    req->fmt.index >= limit)
			return -EINVAL;
		q->table = J10_FORMATS;
	} else if (cmd == VIDIOC_ENUM_FRAMESIZES) {
		if (req->size.index || !req->size.pixel_format)
			return -EINVAL;
		q->table = J10_SIZES;
	} else {
		return -ENOTTY;
	}
	q->codec = codec;
	ret = j10_vcu_caps(&before);
	if (ret)
		return ret;
	ret = j10_vcu_query(q);
	if (ret)
		return ret;
	if (!q->count || q->count > limit)
		return -EBADMSG;
	ret = j10_vcu_caps(&after);
	if (ret)
		return ret;
	if (memcmp(&before, &after, sizeof(before)))
		return -EAGAIN;
	return cmd == VIDIOC_ENUM_FMT ? enumerate_format(q, &req->fmt) :
		enumerate_size(q, &req->size, after.dec_caps);
}
#endif
