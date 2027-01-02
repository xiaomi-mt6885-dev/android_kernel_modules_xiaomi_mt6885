// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 J10 MM OPP and PM QoS provider. No hardware transitions. */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_opp.h>
#include <linux/pm_qos.h>
#include <linux/string.h>
#include <linux/unaligned.h>

#include "constraints.h"

static const char * const domains[] = {
	"disp", "mdp", "cam", "img", "img2",
	"venc", "vdec", "dpe", "ipe", "ccu",
};

static struct j10_mm_tables tables;
static struct platform_device *endpoints[J10_MM_COUNT];

static int __init j10_mm_read_dvfsrc(void)
{
	static const u32 ranges[] = { 0, 0x10012000, 0, 4096, 0, 0x10006000, 0, 4096 };
	struct device_node *np;
	u32 reg[ARRAY_SIZE(ranges)];
	const u8 *tag;
	int len, ret = -EINVAL;

	np = of_find_node_by_path("/dvfsrc@10012000");
	if (!np || !of_device_is_available(np) ||
	    !of_device_is_compatible(np, "mediatek,dvfsrc") ||
	    of_property_present(np, "vcore_ct") || of_property_present(np, "dvfs_v_mode") ||
	    of_property_count_u32_elems(np, "reg") != ARRAY_SIZE(ranges) ||
	    of_property_read_u32_array(np, "reg", reg, ARRAY_SIZE(reg)) ||
	    memcmp(reg, ranges, sizeof(reg)))
		goto out;
	of_node_put(np);

	np = of_find_node_by_path("/chosen");
	if (!np)
		return -ENODEV;
	tag = of_get_property(np, "atag,devinfo", &len);
	if (!tag || len < 136 * 4 || len % 4 || get_unaligned_le32(tag) != (u32)len / 4 - 1)
		goto out;
	j10_mm_bin(&tables, get_unaligned_le32(tag + 135 * 4));
	ret = 0;
out:
	of_node_put(np);
	return ret;
}

static int __init j10_mm_links(struct device_node *np)
{
	struct device_node *top, *buck, *link;
	const char *name;
	u32 refs[2 * ARRAY_SIZE(j10_top)], map[J10_MM_STEPS];
	int i, ret = -EINVAL;

	top = of_find_node_by_path("/topckgen@10000000");
	buck = of_find_node_by_path("/pwrap@10026000/mt6359-pmic/mt6359regulator/buck_vgpu11");
	link = of_parse_phandle(np, "vcore-supply", 0);
	if (!top || !of_device_is_available(top) || !of_device_is_compatible(top, "mediatek,topckgen") ||
	    !buck || !of_device_is_available(buck) || link != buck ||
	    of_property_count_u32_elems(np, "vcore-supply") != 1 ||
	    of_property_read_string(buck, "regulator-name", &name) || strcmp(name, "vgpu11") ||
	    of_property_count_strings(np, "clock-names") != ARRAY_SIZE(j10_top) ||
	    of_property_count_u32_elems(np, "clocks") != ARRAY_SIZE(refs) ||
	    of_property_read_u32_array(np, "clocks", refs, ARRAY_SIZE(refs)) ||
	    of_property_count_u32_elems(np, "vopp_steps") != ARRAY_SIZE(map) ||
	    of_property_read_u32_array(np, "vopp_steps", map, ARRAY_SIZE(map)))
		goto out;

	for (i = 0; i < ARRAY_SIZE(j10_top); ++i)
		if (!top->phandle || refs[2 * i] != top->phandle || refs[2 * i + 1] != j10_top[i])
			goto out;
	for (i = 0; i < J10_MM_STEPS; ++i)
		if (map[i] != i)
			goto out;
	ret = 0;
out:
	of_node_put(link);
	of_node_put(buck);
	of_node_put(top);
	return ret;
}

static int __init j10_mm_read_dt(void)
{
	struct device_node *np;
	int d, s, ret;
	static_assert(ARRAY_SIZE(domains) == J10_MM_COUNT);

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	ret = j10_mm_read_dvfsrc();
	if (ret)
		return ret;
	np = of_find_node_by_path("/mmdvfs_pmqos");
	ret = -ENODEV;
	if (!np || !of_device_is_available(np) ||
	    !of_device_is_compatible(np, "mediatek,mmdvfs_pmqos"))
		goto out;
	ret = j10_mm_links(np);
	if (ret)
		goto out;
	ret = -EINVAL;
	for (d = 0; d < J10_MM_COUNT; ++d) {
		char freq[24], key[24];
		const char *entry;
		u32 row[4];

		snprintf(freq, sizeof(freq), "%s_freq", domains[d]);
		if (of_property_count_strings(np, freq) != J10_MM_STEPS)
			goto out;
		for (s = 0; s < J10_MM_STEPS; ++s) {
			snprintf(key, sizeof(key), "%s_step%d", domains[d], s);
			if (of_property_read_string_index(np, freq, s, &entry) ||
			    strcmp(entry, key) || of_property_count_u32_elems(np, key) != 4 ||
			    of_property_read_u32_array(np, key, row, 4) ||
			    j10_mm_row(&tables, d, s, row))
				goto out;
		}
	}
	ret = 0;
out:
	of_node_put(np);
	return ret;
}

struct device *j10_mmopp_device(unsigned int domain)
{
	if (domain >= J10_MM_COUNT || !endpoints[domain])
		return NULL;
	return &endpoints[domain]->dev;
}
EXPORT_SYMBOL_GPL(j10_mmopp_device);

static void read_limits(struct j10_mm_limits *l)
{
	int d;

	for (d = 0; d < J10_MM_COUNT; ++d) {
		struct device *dev = j10_mmopp_device(d);

		l->floor[d] = dev_pm_qos_read_value(dev, DEV_PM_QOS_MIN_FREQUENCY);
		l->cap[d] = dev_pm_qos_read_value(dev, DEV_PM_QOS_MAX_FREQUENCY);
	}
}

int j10_mmopp_resolve(unsigned int ddr, struct j10_mmopp_plan *out)
{
	struct j10_mm_limits a, b;
	struct j10_mmopp_plan plan;
	int d, ret;

	if (!out)
		return -EINVAL;
	memset(out, 0, sizeof(*out));
	read_limits(&a);
	ret = j10_mm_solve(&tables, &a, ddr, &plan);
	if (ret)
		return ret;

	for (d = 0; d < J10_MM_COUNT; ++d) {
		struct dev_pm_opp *opp;
		bool valid;

		opp = dev_pm_opp_find_freq_exact(j10_mmopp_device(d),
						 plan.khz[d] * 1000UL, true);
		if (IS_ERR(opp))
			return PTR_ERR(opp);
		valid = dev_pm_opp_get_voltage(opp) == tables.uv[plan.step] &&
			dev_pm_opp_get_level(opp) == J10_MM_STEPS - plan.step;
		dev_pm_opp_put(opp);
		if (!valid)
			return -ESTALE;
	}
	read_limits(&b);
	if (memcmp(&a, &b, sizeof(a)))
		return -EAGAIN;
	*out = plan;
	return 0;
}
EXPORT_SYMBOL_GPL(j10_mmopp_resolve);

/* Exercise the kernel QoS and OPP paths before a caller can depend on the
 * module. The requests apply only to the new, clockless endpoints.
 */
static int __init j10_mm_check(void)
{
	struct dev_pm_qos_request floor = {}, cap = {};
	struct j10_mmopp_plan p;
	int ret;

	ret = dev_pm_qos_add_request(j10_mmopp_device(J10_MM_CAM), &floor,
				     DEV_PM_QOS_MIN_FREQUENCY, tables.khz[J10_MM_CAM][2] + 1);
	if (ret < 0)
		return ret;
	ret = j10_mmopp_resolve(J10_DDR_UNREQ, &p);
	if (ret || p.step != 1 || !p.mm_requested) {
		ret = ret ?: -EINVAL;
		goto drop_floor;
	}
	ret = dev_pm_qos_add_request(j10_mmopp_device(J10_MM_DISP), &cap,
				     DEV_PM_QOS_MAX_FREQUENCY, tables.khz[J10_MM_DISP][2]);
	if (ret < 0)
		goto drop_floor;
	ret = j10_mmopp_resolve(J10_DDR_UNREQ, &p) == -ERANGE ? 0 : -EINVAL;
	dev_pm_qos_remove_request(&cap);
drop_floor:
	dev_pm_qos_remove_request(&floor);
	if (ret)
		return ret;
	ret = j10_mmopp_resolve(0, &p);
	if (ret || p.step != 3 || p.mm_requested || p.dvfsrc_opp)
		return ret ?: -EINVAL;
	return 0;
}

static void j10_mm_remove(void)
{
	int d;

	for (d = J10_MM_COUNT - 1; d >= 0; --d) {
		if (!endpoints[d])
			continue;
		dev_pm_opp_remove_all_dynamic(&endpoints[d]->dev);
		platform_device_unregister(endpoints[d]);
		endpoints[d] = NULL;
	}
}

static int __init j10_mm_init(void)
{
	int d, s, ret = j10_mm_read_dt();

	if (ret)
		return ret;
	for (d = 0; d < J10_MM_COUNT; ++d) {
		char name[32];
		struct platform_device *pd;

		snprintf(name, sizeof(name), "j10-mmopp-%s", domains[d]);
		pd = platform_device_register_simple(name, PLATFORM_DEVID_NONE, NULL, 0);
		if (IS_ERR(pd)) {
			ret = PTR_ERR(pd);
			goto fail;
		}
		endpoints[d] = pd;
		for (s = 0; s < J10_MM_STEPS; ++s) {
			struct dev_pm_opp_data opp = {
				.freq = tables.khz[d][s] * 1000UL,
				.u_volt = tables.uv[s],
				.level = J10_MM_STEPS - s,
			};

			ret = dev_pm_opp_add_dynamic(&pd->dev, &opp);
			if (ret)
				goto fail;
		}
		ret = dev_pm_opp_get_opp_count(&pd->dev);
		if (ret != J10_MM_STEPS) {
			ret = ret < 0 ? ret : -EINVAL;
			goto fail;
		}
	}
	ret = j10_mm_check();
	if (ret)
		goto fail;
	pr_info("j10-mmopp: 40 OPPs, shared PM QoS checks passed, nominal VCORE %u/%u/%u/%u uV\n",
		tables.uv[0], tables.uv[1], tables.uv[2], tables.uv[3]);
	return 0;
fail:
	j10_mm_remove();
	return ret;
}
module_init(j10_mm_init);
module_exit(j10_mm_remove);

MODULE_DESCRIPTION("Cezanne MT6885 shared multimedia OPP and PM QoS constraints");
MODULE_LICENSE("GPL");
