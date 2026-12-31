/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SCP_CHECKS_H
#define J10_SCP_CHECKS_H

#define SCP_TCM_BYTES 0x180000
#define SCP_MUX_SEL GENMASK(18, 16)
#define SCP_MUX_GATE BIT(23)
#define SCP_26M_HZ 26000000
#define SCP_PMRC_CON1 0x1ac
#define SCP_FM_CTRL 0x220
#define SCP_FM_ENABLE BIT(12)
#define SCP_FM_TRIGGER BIT(4)

struct j10_pmic_snapshot {
	u32 buck, sram, mode;
};

static inline u32 j10_vreq_mode(void __iomem *gpio)
{
	return (readl(gpio + 0x480) >> 12) & 7;
}

static inline int j10_pmic_read(struct regmap *pmic, struct j10_pmic_snapshot *raw)
{
	int ret;

	ret = regmap_read(pmic, MT6359P_BUCK_VGPU11_SSHUB_CON0, &raw->buck);
	if (!ret)
		ret = regmap_read(pmic, MT6359P_LDO_VSRAM_OTHERS_SSHUB, &raw->sram);
	if (!ret)
		ret = regmap_read(pmic, SCP_PMRC_CON1, &raw->mode);
	return ret;
}

static inline int j10_pmic_check(struct regmap *pmic, struct j10_pmic_snapshot *raw)
{
	int ret = j10_pmic_read(pmic, raw);

	if (ret)
		return ret;
	/* VGPU11 starts at 400000 uV with 6250 uV steps. 575000 is 28. */
	if ((raw->buck & (GENMASK(10, 4) | 1)) != ((28 << 4) | 1) ||
	    (raw->sram & BIT(0)) || (raw->mode & BIT(2)))
		return -EHOSTDOWN;
	return 0;
}

static inline bool firmware_node(struct device_node *np)
{
	const char *num;
	size_t n;

	if (!of_node_name_prefix(np, "mblock-"))
		return false;
	num = kbasename(np->full_name) + strlen("mblock-");
	n = strspn(num, "0123456789");
	return n && !strcmp(num + n, "-SCP-reserved");
}

static inline int j10_firmware(phys_addr_t share, u32 *base)
{
	struct device_node *root __free(device_node) = of_find_node_by_path("/reserved-memory");

	if (!root)
		return -ENODEV;
	*base = 0;
	for_each_available_child_of_node_scoped(root, np) {
		struct reserved_mem *mem;

		if (!firmware_node(np))
			continue;
		if (*base || !of_property_read_bool(np, "no-map") ||
		    of_property_read_bool(np, "reusable"))
			return -EINVAL;
		mem = of_reserved_mem_lookup(np);
		if (!mem || !mem->base || !IS_ALIGNED(mem->base, SZ_4K) ||
		    mem->size != SZ_4M || mem->base > U32_MAX - SZ_4M + 1 ||
		    (share && mem->base < share + 3 * SZ_1M && share < mem->base + SZ_4M))
			return -ERANGE;
		*base = mem->base;
	}
	return *base ? 0 : -ENODEV;
}
#endif
