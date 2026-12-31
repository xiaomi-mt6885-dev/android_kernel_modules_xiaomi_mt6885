// SPDX-License-Identifier: GPL-2.0-only
/* Explicit post-boot J10 SCP calibration and bounded sensor session. */
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/mfd/mt6359p/registers.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_address.h>
#include <linux/of_platform.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/pm_wakeup.h>
#include <linux/regmap.h>
#include <linux/sizes.h>
#include <linux/workqueue.h>

#include "mt6885-clk.h"
#include "j10-nanohub.h"
#include "j10-scp-checks.h"
#include "j10-scp-dt.h"
#include "j10-scp-share.h"
#include "j10-scp-inspect.h"

#define J10_SESSION_MS 120000

static bool start;
module_param(start, bool, 0400);
MODULE_PARM_DESC(start, "Start one bounded session after a successful calibration-only probe");

struct j10_owner {
	struct platform_device *pdev;
	struct device *gpu;
	struct wakeup_source *wake;
	struct mutex lock;
	struct work_struct fault;
	struct delayed_work timeout;
	atomic_t error;
	unsigned int held;
	bool active, awake;
};

/* The earlier boot-only cez-mfg probe directly maps TOP. Its device lock
 * excludes that writer even though it does not use resource reservations.
 * Keep the ULPOSC2 registers reserved until owner removal.
 */
static const struct {
	unsigned long start, size;
} top_meter[] = {
	{ 0x10000140, 4 }, /* CLK_MISC_CFG_0 */
	{ 0x1000017c, 4 }, /* CLK_DBG_CFG */
	{ 0x10000220, 8 }, /* CLK26CALI_0 and CLK26CALI_1 */
};

static void release_meter(void *priv)
{
	struct j10_owner *o = priv;

	while (o->held) {
		unsigned int i = --o->held;

		release_mem_region(top_meter[i].start, top_meter[i].size);
	}
	device_unlock(o->gpu);
}

static int claim_meter(void *priv)
{
	struct j10_owner *o = priv;
	unsigned int i;

	if (!device_trylock(o->gpu))
		return -EBUSY;
	if (!device_is_bound(o->gpu) || strcmp(dev_driver_string(o->gpu), "cez-mfg")) {
		device_unlock(o->gpu);
		return -ENODEV;
	}
	for (i = 0; i < ARRAY_SIZE(top_meter); i++) {
		if (!request_mem_region_exclusive(top_meter[i].start, top_meter[i].size,
						  "j10-scp-meter")) {
			release_meter(o);
			return -EBUSY;
		}
		o->held++;
	}
	return 0;
}

static void owner_stop(struct j10_owner *o)
{
	mutex_lock(&o->lock);
	if (o->active) {
		j10_nanohub_stop(o->pdev);
		o->active = false;
		dev_info(&o->pdev->dev, "SCP session stopped, fault=%d\n",
			 atomic_read(&o->error));
	}
	if (o->awake) {
		__pm_relax(o->wake);
		o->awake = false;
	}
	mutex_unlock(&o->lock);
}

static void owner_timeout(struct work_struct *work)
{
	owner_stop(container_of(to_delayed_work(work), struct j10_owner, timeout));
}

static void owner_fault_work(struct work_struct *work)
{
	owner_stop(container_of(work, struct j10_owner, fault));
}

static void owner_fault(void *priv, int error)
{
	struct j10_owner *o = priv;

	if (!atomic_cmpxchg(&o->error, 0, error))
		schedule_work(&o->fault);
}

static void owner_remove(struct platform_device *pdev)
{
	struct j10_owner *o = platform_get_drvdata(pdev);

	/* Drain producers first, including IRQs and Nanohub report work.
	 * Never wait for a queued worker while holding its lock.
	 */
	owner_stop(o);
	cancel_delayed_work_sync(&o->timeout);
	cancel_work_sync(&o->fault);
}

static int owner_run(struct j10_owner *o, struct device *pmic, bool active)
{
	const struct j10_scp_client client = {
		.pmic = pmic,
		.prepare_sshub = true,
		.claim_meter = claim_meter,
		.release_meter = release_meter,
		.priv = o,
		.fault = owner_fault,
	};
	struct device *dev = &o->pdev->dev;
	u8 trims[3] = {};
	int ret;

	mutex_lock(&o->lock);
	__pm_stay_awake(o->wake);
	o->awake = true;
	if (active) {
		ret = j10_nanohub_start(o->pdev, &client);
		if (!ret) {
			o->active = true;
			ret = atomic_read(&o->error);
			if (!ret && !schedule_delayed_work(&o->timeout,
							    msecs_to_jiffies(J10_SESSION_MS)))
				ret = -EBUSY;
			if (!ret)
				dev_info(dev, "SCP session started, limit=%u ms\n", J10_SESSION_MS);
		}
	} else {
		ret = j10_scp_core_calibrate(o->pdev, &client, trims);
		dev_info(dev, "SCP calibration=%d trims=%u/%u/%u started=0\n",
			 ret, trims[0], trims[1], trims[2]);
	}
	mutex_unlock(&o->lock);
	if (ret || !active)
		owner_remove(o->pdev);
	return ret;
}

static void drop_ref(void *data)
{
	put_device(data);
}

static struct device *find_device(struct device *dev, const char *path, const char *compat)
{
	struct device_node *np __free(device_node) = of_find_node_by_path(path);
	struct platform_device *pdev;
	int ret;

	if (!np || !of_device_is_available(np) || !of_device_is_compatible(np, compat))
		return ERR_PTR(-ENODEV);
	pdev = of_find_device_by_node(np);
	if (!pdev)
		return ERR_PTR(-ENODEV);
	ret = devm_add_action_or_reset(dev, drop_ref, &pdev->dev);
	return ret ? ERR_PTR(ret) : &pdev->dev;
}

static int pin_pmic(struct device *dev, struct device *pmic)
{
	struct j10_pmic_snapshot state;
	struct regmap *map;
	int ret = -ENODEV;

	if (!device_trylock(pmic))
		return -EBUSY;
	if (!device_is_bound(pmic) || !pmic->parent ||
	    !of_device_is_compatible(pmic->parent->of_node, "mediatek,mt6885-pwrap"))
		goto out;
	map = dev_get_regmap(pmic->parent, NULL);
	if (!map)
		goto out;
	ret = j10_pmic_check(map, &state);
	if (ret != -EHOSTDOWN) {
		ret = ret ?: -EBUSY;
		goto out;
	}
	if ((state.buck & BIT(0)) || (state.sram & BIT(0)) || (state.mode & BIT(2))) {
		ret = -EBUSY;
		goto out;
	}
	/* A managed link orders supplier unbind and shutdown after our stop. */
	ret = device_link_add(dev, pmic, DL_FLAG_AUTOREMOVE_CONSUMER) ? 0 : -ENODEV;
out:
	device_unlock(pmic);
	return ret;
}

static void drop_wake(void *data)
{
	wakeup_source_unregister(data);
}

static int __init owner_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct j10_snapshot s = {};
	struct j10_owner *o;
	struct device *pmic;
	int ret;

	if (!j10_matches(dev->of_node) || j10_supply_dt(dev))
		return -ENODEV;
	inspect_board(pdev, &s);
	ret = s.share ?: s.firmware ?: s.mmio ?: s.irqs ?: s.ref ?: s.top ?:
		s.meter ?: s.analog ?: s.gpio;
	if (ret)
		return dev_err_probe(dev, ret, "SCP preflight failed\n");
	o = devm_kzalloc(dev, sizeof(*o), GFP_KERNEL);
	if (!o)
		return -ENOMEM;
	o->pdev = pdev;
	o->gpu = find_device(dev, "/gpufreq", "mediatek,gpufreq");
	if (IS_ERR(o->gpu))
		return PTR_ERR(o->gpu);
	if (!devm_request_mem_region(dev, 0x1000c2c0, 12, "j10-scp-ulposc2"))
		return dev_err_probe(dev, -EBUSY, "ULPOSC2 in use\n");
	pmic = find_device(dev, J10_SCP_PMIC, "mediatek,mt6359-pmic");
	if (IS_ERR(pmic))
		return PTR_ERR(pmic);
	ret = pin_pmic(dev, pmic);
	if (ret)
		return dev_err_probe(dev, ret, "PMIC unavailable\n");
	o->wake = wakeup_source_register(dev, "j10-scp-session");
	if (!o->wake)
		return -ENOMEM;
	ret = devm_add_action_or_reset(dev, drop_wake, o->wake);
	if (ret)
		return ret;
	mutex_init(&o->lock);
	INIT_WORK(&o->fault, owner_fault_work);
	INIT_DELAYED_WORK(&o->timeout, owner_timeout);
	platform_set_drvdata(pdev, o);
	ret = owner_run(o, pmic, start);
	if (ret)
		return dev_err_probe(dev, ret, "SCP probe failed, start=%d\n", start);
	return 0;
}

static int owner_prepare(struct device *dev)
{
	struct j10_owner *o = dev_get_drvdata(dev);
	int ret;

	mutex_lock(&o->lock);
	ret = o->awake ? -EBUSY : 0;
	mutex_unlock(&o->lock);
	return ret;
}

static const struct dev_pm_ops owner_pm = {
	.prepare = owner_prepare,
};

static const struct of_device_id owner_match[] = {
	{ .compatible = "mediatek,scp" },
	{}
};

static struct platform_driver owner_driver = {
	.remove = owner_remove,
	.shutdown = owner_remove,
	.driver = {
		.name = "j10-scp-owner",
		.of_match_table = owner_match,
		.suppress_bind_attrs = true,
		.pm = &owner_pm,
	},
};
module_platform_driver_probe(owner_driver, owner_probe);

MODULE_DESCRIPTION("Cezanne explicit SCP calibration and limited Nanohub session");
MODULE_LICENSE("GPL");
