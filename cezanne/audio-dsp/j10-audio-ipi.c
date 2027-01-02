// SPDX-License-Identifier: GPL-2.0-only
/* 4.14 MT6885 ADSP queue-direct mailboxes, HiFi3 A: 0/1, B: 2/3. */
#include <linux/module.h>
#include "adsp_reserved_mem.h"
#include "j10-mailbox.h"
#include "j10-audio-link.h"

static struct j10_box boxes[4];
static DEFINE_MUTEX(tx_lock);
static_assert(sizeof(struct j10_ipi_frame) == 256);
static_assert(offsetof(struct j10_audio_msg, payload) == 16);

int j10_adsp_audio_send(const struct j10_audio_msg *msg, u32 len)
{
	struct j10_ipi_frame frame;
	struct j10_box *box;
	int core, ret = 0;

	if (!msg)
		return -EINVAL;
	core = j10_audio_pack(&frame, msg, len);
	if (core < 0)
		return core;
	box = &boxes[2 * core];
	mutex_lock(&tx_lock);
	if (readl(box->status) & BIT(0))
		ret = -EBUSY;
	else {
		j10_write_words(box->data, &frame, ALIGN(16 + len, 4));
		writel(BIT(0), box->set);
	}
	mutex_unlock(&tx_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(j10_adsp_audio_send);

int j10_adsp_audio_receive(unsigned int core, struct j10_audio_msg *msg)
{
	struct j10_ipi_frame frame = {};
	struct j10_box *box;
	int ret;

	if (core > 1 || !msg)
		return -EINVAL;
	box = &boxes[2 * core + 1];
	if (!(readl(box->status) & BIT(0)))
		return -EAGAIN;
	j10_read_words(&frame, box->data, 16);
	if (frame.ipi != 9)
		return -ENOMSG;
	if (frame.len < 16 || frame.len > sizeof(frame.msg))
		return -EMSGSIZE;
	j10_read_words(&frame.msg, box->data + 16, ALIGN(frame.len, 4));
	ret = j10_audio_check(&frame.msg, frame.len, false);
	if (ret < 0 || (unsigned int)ret != core)
		return ret < 0 ? ret : -EPROTO;
	memset(msg, 0, sizeof(*msg));
	memcpy(msg, &frame.msg, frame.len);
	return frame.len;
}
EXPORT_SYMBOL_GPL(j10_adsp_audio_receive);

static void unmap_all(void)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(boxes); i++)
		j10_unmap_box(&boxes[i]);
}

static int __init j10_audio_init(void)
{
	struct device_node *np __free(device_node) =
		of_find_node_by_path("/adsp_common@10800000");
	unsigned int i;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") || !np ||
	    !of_device_is_available(np) || !of_device_is_compatible(np, "mediatek,adsp_common") ||
	    adsp_get_reserve_mem_size(ADSP_A_IPI_DMA_MEM_ID) != SZ_1M ||
	    adsp_get_reserve_mem_size(ADSP_B_IPI_DMA_MEM_ID) != SZ_1M)
		return -ENODEV;
	for (i = 0; i < ARRAY_SIZE(boxes); i++) {
		ret = j10_map_box(np, i, &boxes[i], false);
		if (ret) {
			unmap_all();
			return ret;
		}
	}
	return 0;
}
module_init(j10_audio_init);
module_exit(unmap_all);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 ADSP audio IPI transport");
