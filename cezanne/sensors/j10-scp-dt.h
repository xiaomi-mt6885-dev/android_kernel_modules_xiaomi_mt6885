/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SCP_DT_H
#define J10_SCP_DT_H

#define J10_SCP_PMIC "/pwrap@10026000/mt6359-pmic"
#define J10_SCP_TOP "/topckgen@10000000"
#define J10_SCP_GPIO "/gpio@10005000"
#define J10_SCP_APMIXED "/apmixed@1000c000"
#define J10_SCP_APMIXED_SIZE 0xe00

static inline int j10_window(struct device_node *np, u32 base, u32 len)
{
	struct resource res;

	if (!np || !of_device_is_available(np) ||
	    of_address_to_resource(np, 0, &res) || res.start != base ||
	    resource_size(&res) != len)
		return -ENODEV;
	return 0;
}

static inline int j10_ref_check(struct device_node *top, struct device_node *dvfs)
{
	struct device_node *ref __free(device_node) = of_find_node_by_path("/clocks/clk26m");
	u32 ids[3], rate;

	if (j10_window(top, 0x10000000, SZ_4K) ||
	    !dvfs || !ref || !of_device_is_available(dvfs) || !of_device_is_available(ref) ||
	    !of_device_is_compatible(dvfs, "mediatek,scp_dvfs") ||
	    !of_device_is_compatible(top, "mediatek,topckgen") ||
	    !of_device_is_compatible(ref, "fixed-clock") ||
	    of_property_read_u32(ref, "clock-frequency", &rate) || rate != SCP_26M_HZ ||
	    of_property_read_u32_array(dvfs, "clocks", ids, ARRAY_SIZE(ids)) ||
	    ids[0] != top->phandle || ids[1] != TOP_MUX_SCP || ids[2] != ref->phandle ||
	    of_property_match_string(dvfs, "clock-names", "clk_mux") != 0 ||
	    of_property_match_string(dvfs, "clock-names", "clk_pll_0") != 1)
		return -EINVAL;
	return 0;
}

static inline bool j10_matches(struct device_node *node)
{
	const char *enable;
	u32 size;

	return of_machine_is_compatible("xiaomi,cezanne") &&
		of_machine_is_compatible("mediatek,mt6885") &&
		node && of_device_is_available(node) &&
		of_device_is_compatible(node, "mediatek,scp") &&
		!of_property_read_string(node, "core_0", &enable) && !strcmp(enable, "enable") &&
		!of_property_read_u32(node, "scp_sramSize", &size) && size == SCP_TCM_BYTES;
}

static inline struct resource *j10_resource(struct platform_device *pdev, const char *name,
					   u32 base, u32 size)
{
	struct resource *r = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);

	if (!r || (r->flags & (IORESOURCE_DISABLED | IORESOURCE_UNSET)) ||
	    r->start != base || resource_size(r) != size)
		return NULL;
	return r;
}

#define J10_SSHUB_NODE J10_SCP_PMIC "/mt6359regulator/buck-vcore-sshub"

static inline int j10_supply_dt(struct device *dev)
{
	struct device_node *np __free(device_node) = of_find_node_by_path(J10_SSHUB_NODE);
	u32 handle, min_uv, max_uv;
	const char *name;

	if (!np || !of_device_is_available(np) || !np->phandle ||
	    of_property_read_string(np, "regulator-name", &name) || strcmp(name, "vcore_sshub") ||
	    of_property_count_u32_elems(dev->of_node, "vcore-sshub-supply") != 1 ||
	    of_property_read_u32(dev->of_node, "vcore-sshub-supply", &handle) ||
	    handle != np->phandle ||
	    of_property_read_u32(np, "regulator-min-microvolt", &min_uv) ||
	    of_property_read_u32(np, "regulator-max-microvolt", &max_uv) ||
	    min_uv != 400000 || max_uv != 1193750 ||
	    of_property_read_bool(np, "regulator-boot-on") ||
	    of_property_read_bool(np, "regulator-always-on"))
		return -ENODEV;
	return 0;
}
#endif
