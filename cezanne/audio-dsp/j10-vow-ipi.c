// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 VOW v02: SCP1 uses the dedicated 64-bit slot mailbox zero. */
#include <linux/module.h>
#include "j10-scp-memory.h"
#include "j10-mailbox.h"
#include "j10-audio-link.h"

static struct j10_box vow;
static DEFINE_MUTEX(tx_lock);
static_assert(sizeof(struct vow_ipi_send_info) == 4 * PIN_OUT_SIZE_AUDIO_VOW_1);
static_assert(sizeof(struct vow_ipi_ack_info) == 4 * PIN_IN_SIZE_AUDIO_VOW_ACK_1);
static_assert(sizeof(struct vow_ipi_receive_info) == 4 * PIN_IN_SIZE_AUDIO_VOW_1);
static_assert(J10_VOW_RX_SLOT * 8 + sizeof(struct vow_ipi_receive_info) <= 256);

int j10_vow_send(u8 id, const u32 *payload, size_t words, bool need_ack)
{
	struct vow_ipi_send_info msg;
	int ret;

	ret = j10_vow_pack(&msg, id, payload, words, need_ack);
	if (ret)
		return ret;
	mutex_lock(&tx_lock);
	if ((readl(vow.set) & BIT(0)) || (readl(vow.status) & BIT(J10_VOW_ACK_SLOT)))
		ret = -EBUSY;
	else {
		j10_write_words(vow.data, &msg, sizeof(msg));
		writel(BIT(0), vow.set);
	}
	mutex_unlock(&tx_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(j10_vow_send);

int j10_vow_receive(struct vow_ipi_ack_info *ack, struct vow_ipi_receive_info *event)
{
	struct vow_ipi_ack_info reply = {};
	struct vow_ipi_receive_info rx = {};
	u32 pins;

	if (!ack || !event)
		return -EINVAL;
	pins = readl(vow.status) & (BIT(J10_VOW_ACK_SLOT) | BIT(J10_VOW_RX_SLOT));
	if (!pins)
		return -EAGAIN;
	if (pins & BIT(J10_VOW_ACK_SLOT)) {
		j10_read_words(&reply, vow.data + J10_VOW_ACK_SLOT * 8, sizeof(reply));
		if (reply.msg_need_ack != VOW_IPI_ACK_BACK)
			return -EPROTO;
	}
	if (pins & BIT(J10_VOW_RX_SLOT)) {
		void __iomem *src = vow.data + J10_VOW_RX_SLOT * 8;

		j10_read_words(&rx, src, 8);
		if (rx.msg_length > VOW_IPI_RECEIVE_LENGTH)
			return -EMSGSIZE;
		j10_read_words(rx.msg_data, src + 8, rx.msg_length * sizeof(u32));
	}
	*ack = reply;
	*event = rx;
	return pins;
}
EXPORT_SYMBOL_GPL(j10_vow_receive);

static int __init j10_vow_init(void)
{
	struct device_node *np __free(device_node) = of_find_node_by_path("/scp@10700000");

	if (!of_machine_is_compatible("xiaomi,cezanne") || !np ||
	    !of_device_is_available(np) || !of_device_is_compatible(np, "mediatek,scp") ||
	    scp_get_reserve_mem_size(VOW_MEM_ID) != 0x4a700 ||
	    scp_get_reserve_mem_size(AUDIO_IPI_MEM_ID) != 0x19000 ||
	    scp_get_reserve_mem_size(VOW_BARGEIN_MEM_ID) != 0x4600)
		return -ENODEV;
	return j10_map_box(np, 0, &vow, true);
}

static void __exit j10_vow_exit(void)
{
	j10_unmap_box(&vow);
}
module_init(j10_vow_init);
module_exit(j10_vow_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 VOW v02 IPI transport");
