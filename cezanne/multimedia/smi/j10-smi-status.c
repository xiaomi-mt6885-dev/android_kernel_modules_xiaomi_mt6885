// SPDX-License-Identifier: GPL-2.0-only
/* Read-only Cezanne MT6885 SMI/LARB inventory and 4.14 route verifier. */
#include <linux/types.h>
#include <asm/byteorder.h>
#include <linux/init.h>
#include <linux/ioport.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/param.h>
#include "smi_ports.h"

static unsigned int mask_from_m4u(const struct device_node *m4u)
{
	const __be32 *cells;
	struct device_node *larb;
	int len, i;
	u32 id;
	unsigned int mask = 0;

	cells = of_get_property(m4u, "mediatek,larbs", &len);
	if (!cells || len <= 0)
		return 0;
	for (i = 0; i < len / (int)sizeof(*cells); i++) {
		larb = of_find_node_by_phandle(be32_to_cpup(&cells[i]));
		if (!larb)
			continue;
		if (!of_property_read_u32(larb, "mediatek,larb-id", &id) &&
		    id < J10_SMI_LARB_COUNT)
			mask |= BIT(id);
		of_node_put(larb);
	}
	return mask;
}

static int provider_index(const struct device_node *provider)
{
	u32 index;
	if (!provider || of_property_read_u32(provider, "cell-index", &index))
		return -1;
	return index < 2 ? (int)index : -1;
}

static int route_check(const struct device_node *np, unsigned int *pairs)
{
	const __be32 *cells;
	struct device_node *provider;
	int len, i, bad = 0;

	cells = of_get_property(np, "iommus", &len);
	if (!cells || len < (int)(2 * sizeof(*cells)))
		return 0;
	for (i = 0; i + 1 < len / (int)sizeof(*cells); i += 2) {
		u32 phandle = be32_to_cpup(&cells[i]);
		u32 port_id = be32_to_cpup(&cells[i + 1]);
		unsigned int larb = port_id >> 5, port = port_id & 0x1f;
		int owner, index;

		(*pairs)++;
		provider = of_find_node_by_phandle(phandle);
		index = provider_index(provider);
		owner = j10_smi_port_valid(larb, port) ? j10_smi_m4u_owner(larb) : -2;
		if (index < 0 || owner < 0 || index != owner)
			bad++;
		of_node_put(provider);
	}
	return bad;
}

static int report_get(char *buf, const struct kernel_param *kp)
{
	struct device_node *np;
	struct resource res;
	u32 seen = 0, common_mask = 0;
	unsigned int larbs = 0, larb_bad = 0, commons = 0, common_bad = 0;
	unsigned int routes = 0, pairs = 0, route_bad = 0, m4u0 = 0, m4u1 = 0;
	int len = 0;
	(void)kp;
	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	for_each_compatible_node(np, NULL, "mediatek,smi_larb") {
		u32 id;
		larbs++;
		if (of_property_read_u32(np, "mediatek,larb-id", &id) ||
		    id >= J10_SMI_LARB_COUNT || (seen & BIT(id))) {
			larb_bad++;
			continue;
		}
		seen |= BIT(id);
		if (!j10_smi_port_count[id] || of_address_to_resource(np, 0, &res))
			larb_bad++;
	}
	for_each_compatible_node(np, NULL, "mediatek,smi_common") {
		u32 id;
		commons++;
		if (of_property_read_u32(np, "mediatek,smi-id", &id) ||
		    id < J10_SMI_LARB_COUNT ||
		    id >= J10_SMI_LARB_COUNT + J10_SMI_COMMON_COUNT ||
		    (common_mask & BIT(id - J10_SMI_LARB_COUNT))) {
			common_bad++;
			continue;
		}
		common_mask |= BIT(id - J10_SMI_LARB_COUNT);
	}
	for_each_compatible_node(np, NULL, "mediatek,iommu_v0") {
		u32 index;
		if (of_property_read_u32(np, "cell-index", &index) || index > 1)
			continue;
		if (index == 0)
			m4u0 |= mask_from_m4u(np);
		else
			m4u1 |= mask_from_m4u(np);
	}
#define CHECK_COMPATIBLE(_c) do { \
	for_each_compatible_node(np, NULL, _c) { \
		routes++; route_bad += route_check(np, &pairs); \
	} } while (0)
	CHECK_COMPATIBLE("mediatek,mt6885-vcodec-dec");
	CHECK_COMPATIBLE("mediatek,mt6885-vcodec-enc");
	CHECK_COMPATIBLE("mediatek,jpgenc");
	CHECK_COMPATIBLE("mediatek,jpgdec");
#undef CHECK_COMPATIBLE
	len += sysfs_emit_at(buf, len,
		"gate=cezanne/mt6885 larb=%u/%u common=%u/%u missing_larb=0x%08x missing_common=0x%03x\n",
		larbs, J10_SMI_LARB_COUNT, commons, J10_SMI_COMMON_COUNT,
		(u32)((BIT(J10_SMI_LARB_COUNT) - 1) & ~seen),
		(u32)((BIT(J10_SMI_COMMON_COUNT) - 1) & ~common_mask));
	len += sysfs_emit_at(buf, len,
		"larb_bad=%u common_bad=%u m4u0_dt=0x%08x m4u1_dt=0x%08x routes=%u pairs=%u route_bad=%u\n",
		larb_bad, common_bad, m4u0, m4u1, routes, pairs, route_bad);
	for (unsigned int i = 0; i < J10_SMI_LARB_COUNT && len < PAGE_SIZE - 64; i++)
		len += sysfs_emit_at(buf, len, "larb%u ports=%u tf=0x%02x owner=%d%s\n", i,
			j10_smi_port_count[i], j10_smi_tf_larb[i], j10_smi_m4u_owner(i),
			seen & BIT(i) ? " present" : " missing");
	return len;
}

static const struct kernel_param_ops report_ops = { .get = report_get };
module_param_cb(report, &report_ops, NULL, 0400);
MODULE_PARM_DESC(report, "read-only MT6885 SMI/LARB and 4.14 route inventory");

static int __init j10_smi_init(void)
{
	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	pr_info("j10-smi-status: read-only inventory enabled\n");
	return 0;
}
module_init(j10_smi_init);
MODULE_DESCRIPTION("Cezanne MT6885 read-only SMI/LARB inventory");
MODULE_LICENSE("GPL");
