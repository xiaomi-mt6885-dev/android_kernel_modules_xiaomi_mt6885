/* SPDX-License-Identifier: GPL-2.0-only */
/* LK preload directory layout, stock apusys/vpu/{p1,mt6885}. */
#ifndef J10_VPU_H
#define J10_VPU_H
#include <linux/ioctl.h>
#include <linux/types.h>
#ifdef __KERNEL__
#include <linux/string.h>
#include <linux/errno.h>
#else
#include <string.h>
#include <errno.h>
#endif
#define VPU_IMAGES 3
#define VPU_CORES 3
#define VPU_MAX_DIR 0x40000U
#define VPU_MAX_BIN 0x4000000U
struct j10_image {
	__u32 version, build_date, algorithms[VPU_CORES], pre_segments[VPU_CORES];
};
struct j10_layout {
	__u32 size, head, pre, algo[3], iram[VPU_CORES][3];
};
#define J10_VPU_LAYOUT _IOR('J', 23, struct j10_layout)
#define J10_VPU_INDEX _IOR('J', 24, struct j10_image[VPU_IMAGES])

struct j10_header {
	__u32 version, date, desc[8], bytes, image_size, mem_size;
	__u32 segments, seg_off, seg_size, preloads, pre_off, pre_size;
	__u32 algorithms, algo_off, reserved[4];
};
struct j10_algo {
	__u32 cores, offset, length;
	char name[32];
};
struct j10_pre {
	__u32 cores, offset, addr, memsz, filesz, flags, info, reserved;
	char name[32];
};

static inline int j10_layout_check(const struct j10_layout *l)
{
	unsigned int i;
	__u32 end;

	if (l->size > VPU_MAX_BIN || l->head >= l->pre || l->pre >= l->size ||
	    (l->head | l->pre | l->size) & 4095 ||
	    l->pre - l->head > VPU_MAX_DIR || l->algo[0] ||
	    l->algo[2] != 0xc00000 || !l->algo[1] ||
	    l->head < l->algo[2] || l->algo[1] > l->head - l->algo[2])
		return -EINVAL;
	end = l->algo[2] + l->algo[1];
	for (i = 0; i < VPU_CORES; i++) {
		const __u32 *r = l->iram[i];

		if (r[0] || r[1] != 0x10000U || r[2] < end ||
		    r[2] > l->head - r[1] || (r[2] & 4095))
			return -EINVAL;
		end = r[2] + r[1];
	}
	return 0;
}

static inline int j10_table(__u32 count, __u32 offset, __u32 stride, __u32 bytes)
{
	return !count || (!(offset & 3) && offset >= sizeof(struct j10_header) &&
			  offset <= bytes && count <= (bytes - offset) / stride);
}

/* 'dir' is an immutable copy of only [img-head, pre-bin). Little-endian. */
static inline int j10_index(const struct j10_layout *l, const __u8 *dir,
			    __u32 bytes, struct j10_image out[VPU_IMAGES])
{
	unsigned int image, i, core;

	if (j10_layout_check(l) || bytes != l->pre - l->head)
		return -EINVAL;
	memset(out, 0, VPU_IMAGES * sizeof(*out));
	for (image = 0; image < VPU_IMAGES; image++) {
		struct j10_header h;

		if (bytes < sizeof(h))
			return -EBADMSG;
		memcpy(&h, dir, sizeof(h));
		if (h.bytes < sizeof(h) || h.bytes > bytes || (h.bytes & 3) ||
		    !j10_table(h.algorithms, h.algo_off, sizeof(struct j10_algo), h.bytes) ||
		    !j10_table(h.preloads, h.pre_off, sizeof(struct j10_pre), h.bytes) ||
		    !j10_table(h.segments, h.seg_off, 20, h.bytes))
			return -EBADMSG;
		out[image].version = h.version;
		out[image].build_date = h.date;
		for (i = 0; i < h.algorithms; i++) {
			struct j10_algo a;
			__u32 end = l->algo[2] + l->algo[1];

			memcpy(&a, dir + h.algo_off + i * sizeof(a), sizeof(a));
			if (!a.length || a.offset < l->algo[2] || a.offset >= end ||
			    a.length > end - a.offset || !a.name[0])
				return -EBADMSG;
			for (core = 0; core < VPU_CORES; core++)
				if (a.cores & (1U << core))
					out[image].algorithms[core]++;
		}
		for (i = 0; i < h.preloads; i++) {
			struct j10_pre p;

			memcpy(&p, dir + h.pre_off + i * sizeof(p), sizeof(p));
			if (p.filesz && (p.offset < l->pre || p.offset >= l->size ||
					 p.filesz > l->size - p.offset))
				return -EBADMSG;
			for (core = 0; core < VPU_CORES; core++)
				if (p.cores & (1U << core))
					out[image].pre_segments[core]++;
		}
		bytes -= h.bytes;
		dir += h.bytes;
	}
	return 0;
}
#endif
