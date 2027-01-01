// SPDX-License-Identifier: GPL-2.0-only
/* Link only with a private copy of the power worker. No hardware or HAL. */
#define pr_fmt(fmt) "j10-wifi-worker-test: " fmt

#include <linux/atomic.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/module.h>
#include <linux/workqueue.h>

#include "wifi_pwr_on.h"
#include "j10_worker.h"

#ifndef J10_WIFI_TIMEOUT_MS
#define J10_WIFI_TIMEOUT_MS WIFI_PWR_ON_TIMEOUT
#endif

static int status = -EINPROGRESS;
static unsigned int checks;
module_param(status, int, 0444);
module_param(checks, uint, 0444);

static atomic_t probes = ATOMIC_INIT(0);
static atomic_t removes = ATOMIC_INIT(0);
static atomic_t cal_polls = ATOMIC_INIT(0);
static bool calibrating, hold_probe;
static int probe_result, remove_result;
static DECLARE_COMPLETION(release_probe);
static DECLARE_COMPLETION(probe_returned);

uint8_t get_pre_cal_status(void)
{
	if (!READ_ONCE(calibrating))
		return 0;
	atomic_inc(&cal_polls);
	return 1;
}

static int mock_probe(void)
{
	atomic_inc(&probes);
	if (READ_ONCE(hold_probe)) {
		/* Keep the caller's retry strictly inside the old operation. */
		if (!wait_for_completion_timeout(&release_probe,
				msecs_to_jiffies(4 * J10_WIFI_TIMEOUT_MS + 500)))
			return -ETIMEDOUT;
		complete(&probe_returned);
	}
	return READ_ONCE(probe_result);
}

static void release_mock_probe(struct work_struct *work)
{
	complete(&release_probe);
}
static DECLARE_DELAYED_WORK(release_work, release_mock_probe);

static int mock_remove(void)
{
	atomic_inc(&removes);
	return READ_ONCE(remove_result);
}

static struct MTK_WCN_WLAN_CB_INFO callbacks = {
	.wlan_probe_cb = mock_probe,
	.wlan_remove_cb = mock_remove,
};

#define CHECK(expr) do {							\
	if (!(expr)) {								\
		pr_err("line %d failed: %s\n", __LINE__, #expr);		\
		return -EINVAL;							\
	}									\
	checks++;								\
} while (0)

#define ON() mtk_wcn_wlan_func_ctrl(WLAN_OPID_FUNC_ON)
#define OFF() mtk_wcn_wlan_func_ctrl(WLAN_OPID_FUNC_OFF)

static int __init exercise(void)
{
	struct MTK_WCN_WLAN_CB_INFO incomplete = { .wlan_probe_cb = mock_probe };
	int i;

	CHECK(mtk_wcn_wlan_reg(NULL) != 0);
	CHECK(mtk_wcn_wlan_reg(&incomplete) != 0);
	incomplete.wlan_probe_cb = NULL;
	incomplete.wlan_remove_cb = mock_remove;
	CHECK(mtk_wcn_wlan_reg(&incomplete) != 0);
	CHECK(ON() == MTK_WCN_BOOL_FALSE);
	CHECK(!mtk_wcn_wlan_reg(&callbacks));
	CHECK(mtk_wcn_wlan_reg(&callbacks) != 0);
	CHECK(mtk_wcn_wlan_func_ctrl(WLAN_OPID_MAX) == MTK_WCN_BOOL_FALSE);
	CHECK(OFF() == MTK_WCN_BOOL_TRUE);
	CHECK(!atomic_read(&probes) && !atomic_read(&removes));

	WRITE_ONCE(probe_result, -EIO);
	CHECK(ON() == MTK_WCN_BOOL_FALSE);
	CHECK(OFF() == MTK_WCN_BOOL_TRUE);
	WRITE_ONCE(probe_result, 0);
	CHECK(ON() == MTK_WCN_BOOL_TRUE);
	CHECK(ON() == MTK_WCN_BOOL_TRUE);
	CHECK(atomic_read(&probes) == 2 && !atomic_read(&removes));

	WRITE_ONCE(remove_result, -EIO);
	CHECK(OFF() == MTK_WCN_BOOL_FALSE);
	CHECK(ON() == MTK_WCN_BOOL_TRUE);
	WRITE_ONCE(remove_result, 0);
	CHECK(OFF() == MTK_WCN_BOOL_TRUE);
	CHECK(OFF() == MTK_WCN_BOOL_TRUE);
	CHECK(atomic_read(&probes) == 2 && atomic_read(&removes) == 2);

	WRITE_ONCE(hold_probe, true);
	CHECK(ON() == MTK_WCN_BOOL_FALSE);
	CHECK(atomic_read(&probes) == 3);
	CHECK(j10_wlan_busy() && j10_wlan_active_or_busy() && !j10_wlan_is_active());
	CHECK(OFF() == MTK_WCN_BOOL_FALSE);
	CHECK(atomic_read(&removes) == 2);
	WRITE_ONCE(remove_result, -EIO);
	complete(&release_probe);
	CHECK(wait_for_completion_timeout(&probe_returned, msecs_to_jiffies(1000)));
	WRITE_ONCE(hold_probe, false);

	/* The callback can signal us before the worker publishes its result. */
	for (i = 0; i < 50 && !j10_wlan_is_active(); i++) {
		if (!j10_wlan_active_or_busy())
			break;
		usleep_range(5000, 6000);
	}
	CHECK(j10_wlan_is_active() && j10_wlan_active_or_busy());

	/* A late ON success must never satisfy the next, failing OFF. */
	for (i = 0; i < 50; i++) {
		CHECK(OFF() == MTK_WCN_BOOL_FALSE);
		if (atomic_read(&removes) != 2)
			break;
		usleep_range(5000, 6000);
	}
	CHECK(atomic_read(&removes) == 3);
	CHECK(j10_wlan_is_active() && j10_wlan_active_or_busy());
	WRITE_ONCE(remove_result, 0);
	CHECK(OFF() == MTK_WCN_BOOL_TRUE);
	CHECK(atomic_read(&removes) == 4);
	CHECK(!j10_wlan_busy() && !j10_wlan_is_active() && !j10_wlan_active_or_busy());

	/* Releasing calibration after caller timeout must not start a probe. */
	WRITE_ONCE(calibrating, true);
	CHECK(ON() == MTK_WCN_BOOL_FALSE);
	CHECK(atomic_read(&cal_polls) > 0);
	WRITE_ONCE(calibrating, false);
	msleep(350);
	CHECK(OFF() == MTK_WCN_BOOL_TRUE);
	CHECK(atomic_read(&probes) == 3 && atomic_read(&removes) == 4);
	CHECK(ON() == MTK_WCN_BOOL_TRUE);
	CHECK(OFF() == MTK_WCN_BOOL_TRUE);
	CHECK(atomic_read(&probes) == 4 && atomic_read(&removes) == 5);
	return 0;
}

static int __init exercise_reset(void)
{
	bool returned;
	int rc;

	/* A chip reset invalidates the old ON even when re-probe fails. */
	CHECK(ON() == MTK_WCN_BOOL_TRUE);
	CHECK(j10_wlan_is_active());
	CHECK(j10_wlan_reset_on() == MTK_WCN_BOOL_TRUE);
	CHECK(atomic_read(&probes) == 6 && atomic_read(&removes) == 5);
	CHECK(j10_wlan_is_active());
	WRITE_ONCE(probe_result, -EIO);
	CHECK(j10_wlan_reset_on() == MTK_WCN_BOOL_FALSE);
	CHECK(!j10_wlan_busy() && !j10_wlan_is_active() && !j10_wlan_active_or_busy());
	CHECK(atomic_read(&probes) == 7);
	WRITE_ONCE(probe_result, 0);
	CHECK(ON() == MTK_WCN_BOOL_TRUE);
	CHECK(OFF() == MTK_WCN_BOOL_TRUE);
	CHECK(atomic_read(&probes) == 8 && atomic_read(&removes) == 6);

	/* Unregister must drain a probe even after its caller timed out. */
	reinit_completion(&probe_returned);
	reinit_completion(&release_probe);
	WRITE_ONCE(hold_probe, true);
	CHECK(ON() == MTK_WCN_BOOL_FALSE);
	CHECK(atomic_read(&probes) == 9);
	CHECK(j10_wlan_busy() && j10_wlan_active_or_busy() && !j10_wlan_is_active());
	CHECK(schedule_delayed_work(&release_work, msecs_to_jiffies(50)));
	rc = mtk_wcn_wlan_unreg();
	returned = completion_done(&probe_returned);
	cancel_delayed_work_sync(&release_work);
	WRITE_ONCE(hold_probe, false);
	CHECK(!rc && returned);
	CHECK(!j10_wlan_busy() && !j10_wlan_is_active() && !j10_wlan_active_or_busy());
	CHECK(ON() == MTK_WCN_BOOL_FALSE);
	CHECK(!mtk_wcn_wlan_reg(&callbacks));
	return 0;
}

static int __init smoke_init(void)
{
	int rc, unreg, stop;

	rc = wifi_pwr_on_init();
	if (rc)
		return rc;
	rc = exercise();
	if (!rc)
		rc = exercise_reset();
	/* On every assertion failure release both waits before draining. */
	WRITE_ONCE(calibrating, false);
	complete_all(&release_probe);
	cancel_delayed_work_sync(&release_work);
	unreg = mtk_wcn_wlan_unreg();
	if (!rc && (unreg || ON() != MTK_WCN_BOOL_FALSE))
		rc = -EINVAL;
	stop = wifi_pwr_on_deinit();
	if (!rc && (stop || ON() != MTK_WCN_BOOL_FALSE ||
		    atomic_read(&probes) != 9 || atomic_read(&removes) != 6))
		rc = -EINVAL;

	status = rc;
	pr_info("status=%d checks=%u probe=%d remove=%d precal=%d unreg=%d deinit=%d\n",
		status, checks, atomic_read(&probes), atomic_read(&removes),
		atomic_read(&cal_polls), unreg, stop);
	return rc;
}

static void __exit smoke_exit(void)
{
	/* The worker and callback registrations are gone before init returns. */
}

module_init(smoke_init);
module_exit(smoke_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("J10 Wi-Fi power worker test with mock callbacks");
