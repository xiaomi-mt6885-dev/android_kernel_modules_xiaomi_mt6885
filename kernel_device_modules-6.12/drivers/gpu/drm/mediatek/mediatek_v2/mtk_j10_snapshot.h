/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __MTK_J10_SNAPSHOT_H__
#define __MTK_J10_SNAPSHOT_H__

#include <linux/types.h>

struct drm_connector;

ssize_t mtk_j10_drm_snapshot(struct drm_connector *conn, char *buf);

#endif
