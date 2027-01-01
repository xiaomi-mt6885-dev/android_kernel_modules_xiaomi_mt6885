/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_WIFI_WORKER_H
#define J10_WIFI_WORKER_H

int mtk_wcn_wlan_unreg(void);
int j10_wlan_reset_on(void);
bool j10_wlan_active_or_busy(void);
bool j10_wlan_is_active(void);
bool j10_wlan_busy(void);

#endif
