// SPDX-License-Identifier: GPL-2.0-only
/* Restore J10's RTC fast boot request before the regular restart path. */
#include <linux/mfd/mt6359p/registers.h>
#include <linux/mfd/mt6397/rtc.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/reboot.h>
#include <linux/regmap.h>
#include <linux/string.h>

#define J10_RTC_NODE		"/pwrap@10026000/mt6359-pmic/mt6359_rtc"
#define J10_RTC_FAST_BOOT	BIT(13)
#define J10_BUSY_TIMEOUT_US	500000

/* Stock mt6358-misc.c offsets use the DSN base. The current MFD resource
 * starts at BBPU, eight bytes further into the same MT6359P RTC block.
 */
static_assert(MT6359P_RTC_DSN_ID + 0x08 == MT6359P_RTC_BBPU);
static_assert(MT6359P_RTC_DSN_ID + 0x34 == MT6359P_RTC_PDN1);
static_assert(MT6359P_RTC_DSN_ID + 0x42 == MT6359P_RTC_WRTGR);
static_assert(MT6359P_RTC_BBPU + RTC_PDN1 == MT6359P_RTC_PDN1);
static_assert(MT6359P_RTC_BBPU + RTC_WRTGR_MT6359P == MT6359P_RTC_WRTGR);

static int j10_mark_fast(struct mt6397_rtc *rtc)
{
	struct regmap *map = rtc->regmap;
	unsigned int val;
	int ret;

	/* Use the same lock as the bound rtc-mt6397 alarm and spare users.
	 * A busy or invalid RTC must never prevent the ordinary restart.
	 */
	if (!mutex_trylock(&rtc->lock))
		return -EBUSY;

	ret = regmap_read(map, MT6359P_RTC_BBPU, &val);
	if (ret)
		goto out;
	if (val & RTC_BBPU_CBUSY) {
		ret = -EBUSY;
		goto out;
	}
	ret = regmap_update_bits(map, MT6359P_RTC_PDN1, J10_RTC_FAST_BOOT,
				 J10_RTC_FAST_BOOT);
	if (ret)
		goto out;
	ret = regmap_write(map, MT6359P_RTC_WRTGR, 1);
	if (ret)
		goto out;
	ret = regmap_read_poll_timeout(map, MT6359P_RTC_BBPU, val,
				       !(val & RTC_BBPU_CBUSY),
				       MTK_RTC_POLL_DELAY_US, J10_BUSY_TIMEOUT_US);
	if (ret)
		goto out;
	ret = regmap_read(map, MT6359P_RTC_PDN1, &val);
	if (!ret && !(val & J10_RTC_FAST_BOOT))
		ret = -EIO;
out:
	mutex_unlock(&rtc->lock);
	return ret;
}

static int j10_rtc_access(bool mark)
{
	struct device_node *np;
	struct platform_device *pdev = NULL;
	struct mt6397_rtc *rtc;
	struct device *dev;
	struct resource *res;
	int ret = -ENODEV;
	u32 base;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;

	np = of_find_node_by_path(J10_RTC_NODE);
	if (np && of_device_is_available(np) &&
	    of_device_is_compatible(np, "mediatek,mt6359p-rtc") &&
	    !of_property_read_u32(np, "base", &base) &&
	    base == MT6359P_RTC_DSN_ID)
		pdev = of_find_device_by_node(np);
	of_node_put(np);
	if (!pdev)
		return -ENODEV;

	dev = &pdev->dev;
	if (!device_trylock(dev)) {
		ret = -EBUSY;
		goto put;
	}
	if (!device_is_bound(dev) || strcmp(dev_driver_string(dev), "mt6397-rtc") ||
	    !dev->parent || !dev->parent->parent ||
	    !of_device_is_compatible(dev->parent->of_node, "mediatek,mt6359-pmic"))
		goto unlock;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res || (res->flags & (IORESOURCE_DISABLED | IORESOURCE_UNSET)) ||
	    res->start != MT6359P_RTC_BBPU || resource_size(res) != 0x3c)
		goto unlock;

	rtc = platform_get_drvdata(pdev);
	if (!rtc || rtc->addr_base != res->start || !rtc->regmap ||
	    rtc->regmap != dev_get_regmap(dev->parent->parent, NULL) ||
	    !rtc->data || rtc->data->wrtgr != RTC_WRTGR_MT6359P)
		goto unlock;

	ret = mark ? j10_mark_fast(rtc) : 0;
unlock:
	device_unlock(dev);
put:
	put_device(dev);
	return ret;
}

static int j10_reboot_notify(struct notifier_block *nb, unsigned long action,
			     void *cmd)
{
	int ret;

	if (action != SYS_RESTART || !cmd || strcmp(cmd, "bootloader"))
		return NOTIFY_DONE;

	ret = j10_rtc_access(true);
	if (ret)
		pr_err("j10-reboot: RTC fast boot request failed (%d)\n", ret);
	else
		pr_notice("j10-reboot: RTC fast boot request verified\n");
	return NOTIFY_DONE;
}

static struct notifier_block j10_reboot_nb = {
	.notifier_call = j10_reboot_notify,
};

static int __init j10_reboot_init(void)
{
	int ret = j10_rtc_access(false);

	if (ret)
		return ret;
	return register_reboot_notifier(&j10_reboot_nb);
}
module_init(j10_reboot_init);

static void __exit j10_reboot_exit(void)
{
	unregister_reboot_notifier(&j10_reboot_nb);
}
module_exit(j10_reboot_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6359P reboot bootloader notifier");
