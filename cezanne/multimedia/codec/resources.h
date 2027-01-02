/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_CODEC_RESOURCES_H
#define J10_CODEC_RESOURCES_H

/* Read the MT6885 resource descriptors only. No translation to MMIO,
 * IRQ registration, clock acquisition or attachment to an IOMMU domain.
 */
static bool cells(const struct device_node *np, const char *name, const u32 *expected,
		  unsigned int count)
{
	int len;
	const __be32 *prop = of_get_property(np, name, &len);
	unsigned int i;

	if (!prop || len != (int)(count * sizeof(*prop)))
		return false;
	for (i = 0; i < count; i++)
		if (be32_to_cpup(prop + i) != expected[i])
			return false;
	return true;
}

#define CELLS(node, key, ...) cells(node, key, (const u32[]){ __VA_ARGS__ }, \
				     ARRAY_SIZE(((const u32[]){ __VA_ARGS__ })))

static bool source(const char *path, const char *compatible, const char *name,
		   u32 value, u32 *id)
{
	struct device_node *np = of_find_node_by_path(path);
	bool ok = np && of_device_is_available(np) &&
		  of_device_is_compatible(np, compatible) &&
		  CELLS(np, name, value) && np->phandle && np->phandle != ~0U;

	if (ok)
		*id = np->phandle;
	of_node_put(np);
	return ok;
}

static bool codec_dt(bool enc)
{
	static const char dec_names[] = "MT_CG_SOC\0MT_CG_VDEC0\0MT_CG_VDEC1";
	static const char enc_names[] = "MT_CG_VENC0\0MT_CG_VENC1";
	struct device_node *np = of_find_node_by_path(enc ? "/venc@17000000" : "/vdec@16000000");
	u32 vcu, iommu, larb, c0, c1;
	const char *names;
	int len;
	bool ok = false;

	if (!np || !of_device_is_available(np) ||
	    !of_device_is_compatible(np, enc ? "mediatek,mt6885-vcodec-enc" :
					       "mediatek,mt6885-vcodec-dec") ||
	    !source("/vcu@16000000", "mediatek-vcu", "mediatek,vcuid", 0, &vcu) ||
	    !CELLS(np, "mediatek,vcu", vcu) ||
	    !source("/m4u@1411a000", "mediatek,iommu_v0", "#iommu-cells", 1, &iommu) ||
	    !CELLS(np, "iommus", iommu, enc ? 0xe4 : 0x80))
		goto out;
	names = of_get_property(np, "clock-names", &len);
	if (!names)
		goto out;
	if (enc) {
		ok = len == sizeof(enc_names) && !memcmp(names, enc_names, sizeof(enc_names)) &&
		     CELLS(np, "reg", 0, 0x17020000, 0, 0x2000, 0, 0x17820000, 0, 0x2000) &&
		     CELLS(np, "interrupts", 0, 308, 4) &&
		     source("/smi_larb7@17010000", "mediatek,smi_larb7",
			    "mediatek,larb-id", 7, &larb) &&
		     CELLS(np, "mediatek,larb", larb) &&
		     source("/venc_gcon@17000000", "mediatek,venc_gcon", "#clock-cells", 1, &c0) &&
		     source("/venc_c1_gcon@17800000", "mediatek,venc_c1_gcon",
			    "#clock-cells", 1, &c1) &&
		     c0 != c1 && CELLS(np, "clocks", c0, 2, c1, 2);
	} else {
		ok = len == sizeof(dec_names) && !memcmp(names, dec_names, sizeof(dec_names)) &&
		     CELLS(np, "reg", 0, 0x1602f000, 0, 0x1000, 0, 0x16000000, 0, 0x1000,
			   0, 0x16020000, 0, 0x1000, 0, 0x16021000, 0, 0x1000,
			   0, 0x16023000, 0, 0x1000, 0, 0x16025000, 0, 0x4000,
			   0, 0x16010000, 0, 0x1000, 0, 0x16011000, 0, 0x400,
			   0, 0x16004000, 0, 0x1000, 0, 0x1600f000, 0, 0x1000) &&
		     CELLS(np, "interrupts", 0, 424, 4, 0, 425, 4) &&
		     source("/smi_larb4@1602e000", "mediatek,smi_larb4",
			    "mediatek,larb-id", 4, &larb) &&
		     CELLS(np, "mediatek,larb", larb) &&
		     source("/vdec_soc_gcon@1600f000", "mediatek,vdec_soc_gcon",
			    "#clock-cells", 1, &c0) &&
		     source("/vdec_gcon@1602f000", "mediatek,vdec_gcon",
			    "#clock-cells", 1, &c1) &&
		     c0 != c1 && CELLS(np, "clocks", c0, 5, c1, 5, c0, 2);
	}
out:
	of_node_put(np);
	return ok;
}

static bool board_dt(void)
{
	struct device_node *np = of_find_node_by_path("/");
	bool ok = np && of_device_is_compatible(np, "xiaomi,cezanne") &&
		  of_device_is_compatible(np, "mediatek,mt6885") &&
		  CELLS(np, "#address-cells", 2) && CELLS(np, "#size-cells", 2);

	of_node_put(np);
	return ok;
}
#undef CELLS
#endif
