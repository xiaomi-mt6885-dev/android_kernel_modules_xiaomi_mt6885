// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 Wi-Fi power callback worker. Never reuse an in-flight completion. */
#include <linux/completion.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/workqueue.h>
#include "wifi_pwr_on.h"
#include "j10_worker.h"

#ifndef J10_WIFI_TIMEOUT_MS
#define J10_WIFI_TIMEOUT_MS WIFI_PWR_ON_TIMEOUT
#endif

#ifdef J10_WIFI_TEST
#define WLAN_EXPORT(sym)
#else
#define WLAN_EXPORT(sym) EXPORT_SYMBOL(sym)
#endif

static DEFINE_MUTEX(admin_lock);
static DEFINE_MUTEX(state_lock);
static DECLARE_WAIT_QUEUE_HEAD(cal_wait);
static DECLARE_COMPLETION(finished);
static struct MTK_WCN_WLAN_CB_INFO callbacks;
static bool online, registered, active;
static bool busy, abandoned, done, turn_on;
static unsigned long deadline;
static int result;

/* The admin lock serializes publishers. Detach first blocks new requests
 * and then waits outside state_lock until no callback can touch the bus.
 */
static void detach(bool shutdown)
{
	mutex_lock(&state_lock);
	WRITE_ONCE(registered, false);
	if (shutdown)
		online = false;
	mutex_unlock(&state_lock);
	wake_up_all(&cal_wait);
}

static void process_request(struct work_struct *work)
{
	int (*call)(void);
	int rc = -ECANCELED;

	mutex_lock(&state_lock);
	while (registered && !abandoned && turn_on && !active && get_pre_cal_status()) {
		unsigned long now = jiffies;
		unsigned long delay;

		if (time_after_eq(now, deadline))
			goto out;
		delay = min(msecs_to_jiffies(100), deadline - now);
		mutex_unlock(&state_lock);
		wait_event_timeout(cal_wait, READ_ONCE(abandoned) ||
				   !READ_ONCE(registered), delay);
		mutex_lock(&state_lock);
	}
	if (!registered || abandoned || time_after_eq(jiffies, deadline))
		goto out;
	if (turn_on == active) {
		rc = 0;
		goto out;
	}
	call = turn_on ? callbacks.wlan_probe_cb : callbacks.wlan_remove_cb;
	mutex_unlock(&state_lock);
	rc = call();
	mutex_lock(&state_lock);
	/* A timeout cannot cancel a callback that already entered the hardware. */
	if (!rc)
		active = turn_on;
out:
	result = rc;
	done = true;
	if (abandoned)
		busy = false;
	else
		complete(&finished);
	mutex_unlock(&state_lock);
}
static DECLARE_WORK(request, process_request);

int wifi_pwr_on_init(void)
{
	int ret = 0;

	mutex_lock(&admin_lock);
	mutex_lock(&state_lock);
	if (online || busy)
		ret = -EBUSY;
	else
		online = true;
	mutex_unlock(&state_lock);
	mutex_unlock(&admin_lock);
	return ret;
}
WLAN_EXPORT(wifi_pwr_on_init);

static void drain_callbacks(bool shutdown)
{
	detach(shutdown);
	flush_work(&request);
	mutex_lock(&state_lock);
	callbacks = (struct MTK_WCN_WLAN_CB_INFO){};
	active = false;
	mutex_unlock(&state_lock);
}

int wifi_pwr_on_deinit(void)
{
	mutex_lock(&admin_lock);
	drain_callbacks(true);
	mutex_unlock(&admin_lock);
	return 0;
}
WLAN_EXPORT(wifi_pwr_on_deinit);

int mtk_wcn_wlan_reg(struct MTK_WCN_WLAN_CB_INFO *pWlanCbInfo)
{
	int ret = 0;

	if (!pWlanCbInfo || !pWlanCbInfo->wlan_probe_cb || !pWlanCbInfo->wlan_remove_cb)
		return -EINVAL;
	mutex_lock(&admin_lock);
	mutex_lock(&state_lock);
	if (!online)
		ret = -ENODEV;
	else if (registered || busy)
		ret = -EBUSY;
	else {
		callbacks = *pWlanCbInfo;
		WRITE_ONCE(registered, true);
	}
	mutex_unlock(&state_lock);
	mutex_unlock(&admin_lock);
	return ret;
}
WLAN_EXPORT(mtk_wcn_wlan_reg);

int mtk_wcn_wlan_unreg(void)
{
	mutex_lock(&admin_lock);
	drain_callbacks(false);
	mutex_unlock(&admin_lock);
	return 0;
}
WLAN_EXPORT(mtk_wcn_wlan_unreg);

/* Snapshot the callback state, including results arriving after timeout.
 * Readers in the reset and pre-calibration paths may run without wr_mtx.
 */
bool j10_wlan_busy(void)
{
	bool value;

	mutex_lock(&state_lock);
	value = busy;
	mutex_unlock(&state_lock);
	return value;
}

bool j10_wlan_active_or_busy(void)
{
	bool value;

	mutex_lock(&state_lock);
	value = active || busy;
	mutex_unlock(&state_lock);
	return value;
}

bool j10_wlan_is_active(void)
{
	bool value;

	mutex_lock(&state_lock);
	value = active;
	mutex_unlock(&state_lock);
	return value;
}

static int submit(enum ENUM_WLAN_OPID op, bool reset)
{
	const unsigned long timeout = msecs_to_jiffies(J10_WIFI_TIMEOUT_MS);
	bool ok = false;

	if (op != WLAN_OPID_FUNC_ON && op != WLAN_OPID_FUNC_OFF)
		return MTK_WCN_BOOL_FALSE;
	mutex_lock(&state_lock);
	if (!online || !registered || busy)
		goto out;
	if (reset)
		active = false;
	turn_on = op == WLAN_OPID_FUNC_ON;
	busy = true;
	done = false;
	WRITE_ONCE(abandoned, false);
	deadline = jiffies + timeout;
	reinit_completion(&finished);
	if (!queue_work(system_long_wq, &request)) {
		busy = false;
		goto out;
	}
	mutex_unlock(&state_lock);
	if (wait_for_completion_timeout(&finished, timeout)) {
		mutex_lock(&state_lock);
		ok = registered && result == 0;
		busy = false;
	} else {
		mutex_lock(&state_lock);
		WRITE_ONCE(abandoned, true);
		if (done)
			busy = false;
		wake_up_all(&cal_wait);
	}
out:
	mutex_unlock(&state_lock);
	return ok;
}

int mtk_wcn_wlan_func_ctrl(enum ENUM_WLAN_OPID opId)
{
	return submit(opId, false);
}
WLAN_EXPORT(mtk_wcn_wlan_func_ctrl);

int j10_wlan_reset_on(void)
{
	return submit(WLAN_OPID_FUNC_ON, true);
}

MODULE_LICENSE("GPL");
