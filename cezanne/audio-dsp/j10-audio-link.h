/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_AUDIO_LINK_H
#define J10_AUDIO_LINK_H

#include <linux/platform_device.h>
#include "j10-audio-wire.h"

/* The power owner calls I/O with the relevant core awake. RX is a snapshot.
 * The owner must clear SPM and acknowledge exactly the consumed pins after
 * copying and before releasing the core. No access from a stopped owner.
 */
int j10_adsp_audio_send(const struct j10_audio_msg *msg, u32 len);
int j10_adsp_audio_receive(unsigned int core, struct j10_audio_msg *msg);
int j10_vow_send(u8 id, const u32 *payload, size_t words, bool need_ack);
int j10_vow_receive(struct vow_ipi_ack_info *ack, struct vow_ipi_receive_info *event);

#endif
