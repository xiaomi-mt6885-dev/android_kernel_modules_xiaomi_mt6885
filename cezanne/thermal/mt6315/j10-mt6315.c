// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne MT6315 S6/S7. Read-only by default. IRQs require both parent domains.
 * Based on 4.14 mtk_ti_6315.c, Copyright (C) 2019 MediaTek Inc.
 */
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/irqdomain.h>
#include <linux/module.h>
#include <linux/of_irq.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/spmi.h>

#define J10_THERM "/mt6315_them_intr"
#define J10_COMPAT "mediatek,mt6315_therm_intr"
#define J10_BACK 0x10
#define J10_OVER 0x20

static const char * const providers[] = {
	"/spmi@10027000/mt6315@6/mt6315_6_regulator",
	"/spmi@10027000/mt6315@7/mt6315_7_regulator",
};
static const char * const irq_names[] = {
	"6315_6_temp_l", "6315_6_temp_h", "6315_6_rcs0",
	"6315_7_temp_l", "6315_7_temp_h", "6315_7_rcs0",
};

struct j10_sample {
	unsigned int en, mask, pending, raw;
	bool domain;
};

static bool listen;
module_param(listen, bool, 0400);
MODULE_PARM_DESC(listen, "Require MT6315 child IRQ domains and listen on four thermal IRQs");

/* Read the existing SPMI owner's map only under that owner's device lock.
 * No direct SPMI transfers, no private map, no write-to-clear.
 */
static int j10_read(struct device_node *pmic, int n, struct j10_sample *sample)
{
	struct spmi_device *sdev = spmi_find_device_by_of_node(pmic);
	struct regmap *map;
	unsigned int id;
	int ret = -EBUSY;

	if (!sdev)
		return -ENODEV;
	if (!device_trylock(&sdev->dev))
		goto put;
	ret = -ENODEV;
	if (sdev->usid != 6 + n || !device_is_bound(&sdev->dev) ||
	    strcmp(dev_driver_string(&sdev->dev), "mtk-spmi-pmic"))
		goto unlock;
	map = dev_get_regmap(&sdev->dev, NULL);
	if (!map || regmap_get_device(map) != &sdev->dev)
		goto unlock;
	ret = regmap_read(map, 0x0b, &id);
	if (ret || id != 0x15) {
		ret = ret ?: -ENODEV;
		goto unlock;
	}
	ret = regmap_read(map, 0x187, &sample->en);
	if (!ret)
		ret = regmap_read(map, 0x18a, &sample->mask);
	if (!ret)
		ret = regmap_read(map, 0x18d, &sample->pending);
	if (!ret)
		ret = regmap_read(map, 0x18e, &sample->raw);
unlock:
	device_unlock(&sdev->dev);
put:
	put_device(&sdev->dev);
	return ret;
}

/* Check all six descriptors, including the two RCS slots we never request. */
static int j10_layout(struct device_node *np)
{
	int i;

	if (!np || !of_device_is_available(np) || !of_device_is_compatible(np, J10_COMPAT) ||
	    of_irq_count(np) != 6 || of_property_count_strings(np, "interrupt-names") != 6)
		return -EINVAL;
	for (i = 0; i < 6; i++) {
		struct of_phandle_args a;
		struct device_node *node;
		bool ok;

		if (of_property_match_string(np, "interrupt-names", irq_names[i]) != i ||
		    of_irq_parse_one(np, i, &a))
			return -EINVAL;
		node = of_find_node_by_path(providers[i / 3]);
		ok = node && node == a.np && of_device_is_available(node) &&
		     a.args_count == 2 && a.args[0] == (unsigned int)(4 + i % 3) &&
		     a.args[1] == (i % 3 == 2 ? IRQ_TYPE_LEVEL_HIGH : IRQ_TYPE_EDGE_RISING);
		of_node_put(node);
		of_node_put(a.np);
		if (!ok)
			return -EINVAL;
	}
	return 0;
}

/* A managed link protects the IRQ supplier across listener teardown. The
 * monitor does not add links, bind the consumer or allocate IRQ mappings.
 */
static int j10_provider(int n, struct device *consumer, struct j10_sample *sample,
			struct irq_domain **domain)
{
	struct device_node *node = of_find_node_by_path(providers[n]);
	struct device_node *pmic;
	struct platform_device *reg;
	struct irq_domain *d;
	int ret = -ENODEV;

	if (!node)
		return ret;
	pmic = of_get_parent(node);
	if (!pmic || !of_device_is_available(pmic) ||
	    !of_device_is_compatible(pmic, "mediatek,mt6315"))
		goto out;
	reg = of_find_device_by_node(node);
	if (!reg)
		goto out;
	ret = -EBUSY;
	if (!device_trylock(&reg->dev))
		goto put;
	ret = -ENODEV;
	if (!device_is_bound(&reg->dev) ||
	    strcmp(dev_driver_string(&reg->dev), "mt6315-regulator"))
		goto unlock;
	d = irq_find_host(node);
	sample->domain = d && irq_domain_get_of_node(d) == node;
	if (consumer) {
		if (!sample->domain ||
		    !device_link_add(consumer, &reg->dev, DL_FLAG_AUTOREMOVE_CONSUMER))
			goto unlock;
		*domain = d;
	}
	ret = 0;
unlock:
	device_unlock(&reg->dev);
put:
	put_device(&reg->dev);
	if (!ret)
		ret = j10_read(pmic, n, sample);
out:
	of_node_put(pmic);
	of_node_put(node);
	return ret;
}

static int j10_status(char *buf, const struct kernel_param *kp)
{
	struct j10_sample s[2] = {};
	int n, ret, count = 0;

	for (n = 0; n < 2; n++) {
		ret = j10_provider(n, NULL, &s[n], NULL);
		if (ret)
			return ret;
	}
	for (n = 0; n < 2; n++)
		count += sysfs_emit_at(buf, count,
			"S%d domain=%u en=0x%02x mask=0x%02x pending=0x%02x raw=0x%02x back110=%u over125=%u\n",
			6 + n, s[n].domain, s[n].en, s[n].mask, s[n].pending, s[n].raw,
			!!(s[n].raw & J10_BACK), !!(s[n].raw & J10_OVER));
	return count;
}

static int j10_reject(const char *val, const struct kernel_param *kp)
{
	return -EPERM;
}

static const struct kernel_param_ops j10_ops = { .get = j10_status, .set = j10_reject };
module_param_cb(status, &j10_ops, NULL, 0400);
MODULE_PARM_DESC(status, "MT6315 raw thermal comparator and IRQ register snapshot");

struct j10_pair {
	int irq[2];
	unsigned long long count[2];
	bool high_next;
};

struct j10_alarms {
	struct mutex lock;
	struct j10_pair pair[2];
	bool running;
};

static irqreturn_t j10_alarm(int irq, void *data)
{
	struct j10_alarms *alarms = data;
	int n;

	mutex_lock(&alarms->lock);
	for (n = 0; alarms->running && n < 2; n++) {
		struct j10_pair *p = &alarms->pair[n];

		if (p->irq[p->high_next] != irq)
			continue;
		disable_irq_nosync(irq);
		p->count[p->high_next]++;
		p->high_next = !p->high_next;
		enable_irq(p->irq[p->high_next]);
		break;
	}
	mutex_unlock(&alarms->lock);
	return IRQ_HANDLED;
}

static void j10_stop(void *data)
{
	struct j10_alarms *alarms = data;
	int n;

	mutex_lock(&alarms->lock);
	if (alarms->running) {
		alarms->running = false;
		for (n = 0; n < 2; n++) {
			struct j10_pair *p = &alarms->pair[n];

			disable_irq_nosync(p->irq[p->high_next]);
		}
	}
	mutex_unlock(&alarms->lock);
	/* Earlier devres entries free and drain all handlers after this action. */
}

static ssize_t events_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct j10_alarms *a = dev_get_drvdata(dev);
	int n, len = 0;

	mutex_lock(&a->lock);
	for (n = 0; n < 2; n++) {
		struct j10_pair *p = &a->pair[n];

		len += sysfs_emit_at(buf, len, "S%d back110=%llu over125=%llu next=%s\n",
				     n + 6, p->count[0], p->count[1],
				     p->high_next ? "over125" : "back110");
	}
	mutex_unlock(&a->lock);
	return len;
}
static DEVICE_ATTR_RO(events);
static struct attribute *j10_attrs[] = { &dev_attr_events.attr, NULL };
ATTRIBUTE_GROUPS(j10);

static int j10_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = of_find_node_by_path(J10_THERM);
	struct j10_alarms *a;
	int i, j, ret;

	ret = np && dev->of_node == np ? j10_layout(np) : -EINVAL;
	of_node_put(np);
	if (ret)
		return ret;
	a = devm_kzalloc(dev, sizeof(*a), GFP_KERNEL);
	if (!a)
		return -ENOMEM;
	mutex_init(&a->lock);
	dev_set_drvdata(dev, a);
	for (i = 0; i < 2; i++) {
		struct j10_sample s = {};
		struct irq_domain *domain = NULL;
		struct j10_pair *p = &a->pair[i];

		ret = j10_provider(i, dev, &s, &domain);
		if (ret)
			return ret;
		/* Do not take over pre-enabled lines or stale latched alarms. */
		if ((s.en | s.pending | s.mask) & (J10_BACK | J10_OVER))
			return -EBUSY;
		p->high_next = true;
		for (j = 0; j < 2; j++) {
			const char *name = irq_names[3 * i + j];
			struct irq_data *d;
			int irq = platform_get_irq_byname(pdev, name);

			if (irq <= 0)
				return irq ?: -EINVAL;
			d = irq_get_irq_data(irq);
			if (!d || d->domain != domain || irqd_to_hwirq(d) != 4 + j ||
			    irqd_get_trigger_type(d) != IRQ_TYPE_EDGE_RISING)
				return -EINVAL;
			p->irq[j] = irq;
		}
	}
	/* Every line starts disabled. Failed requests cannot leave a partial arm. */
	for (i = 0; i < 2; i++) {
		for (j = 0; j < 2; j++) {
			ret = devm_request_threaded_irq(dev, a->pair[i].irq[j],
					NULL, j10_alarm, IRQF_ONESHOT | IRQF_NO_AUTOEN,
					irq_names[3 * i + j], a);
			if (ret)
				return ret;
		}
	}
	ret = devm_add_action_or_reset(dev, j10_stop, a);
	if (ret)
		return ret;
	mutex_lock(&a->lock);
	a->running = true;
	for (i = 0; i < 2; i++)
		enable_irq(a->pair[i].irq[1]);
	mutex_unlock(&a->lock);
	return 0;
}

static const struct of_device_id j10_match[] = {
	{ .compatible = J10_COMPAT }, {}
};

static struct platform_driver j10_driver = {
	.driver = {
		.name = "j10-mt6315",
		.of_match_table = j10_match,
		.dev_groups = j10_groups,
	},
};

static int __init j10_init(void)
{
	struct device_node *np;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	np = of_find_node_by_path(J10_THERM);
	ret = j10_layout(np);
	of_node_put(np);
	if (ret || !listen)
		return ret;
	return platform_driver_probe(&j10_driver, j10_probe);
}

static void __exit j10_exit(void)
{
	if (listen)
		platform_driver_unregister(&j10_driver);
}

module_init(j10_init);
module_exit(j10_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6315 thermal status and opt-in IRQ consumer");
