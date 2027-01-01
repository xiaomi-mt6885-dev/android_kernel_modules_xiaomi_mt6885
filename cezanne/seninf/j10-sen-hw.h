/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SEN_HW_H
#define J10_SEN_HW_H
#include <linux/clk.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/device.h>
#include "j10-sen-power.h"

#define SEN_BASE 0x1a004000u
#define SEN_LEN 0x8000u /* ends before the first SMI subcommon */
#define CAM_BASE 0x1a000000u

struct sen {
	void __iomem *base[NBLOCKS];
	struct wakeup_source *wake;
	bool cg_region;
	bool sen_region;
};

static unsigned int rd(struct sen *s, enum block b, unsigned int reg)
{
	return readl(s->base[b] + reg);
}

static void wr(struct sen *s, enum block b, unsigned int reg, unsigned int val)
{
	writel(val, s->base[b] + reg);
}

static int wait_mask(struct sen *s, enum block b, unsigned int reg,
		     unsigned int mask, unsigned int expect)
{
	unsigned int value;
	int ret = readl_poll_timeout(s->base[b] + reg, value,
				     (value & mask) == expect, 5, 20000);

	if (ret)
		pr_err("timeout block=%u +%03x value=%08x mask=%08x expected=%08x\n",
		       b, reg, value, mask, expect);
	return ret;
}

static void sen_log(struct sen *s, const char *stage)
{
	pr_info("%s PWR=%08x/%08x CAM=%08x EN/STA1=1:%08x/%08x 2:%08x/%08x MM:%08x/%08x STA0_2=%08x\n",
		stage, rd(s, SPM, 0x16c), rd(s, SPM, 0x170), rd(s, SPM, CAM_PWR),
		rd(s, INFRA, 0x250), rd(s, INFRA, 0x258),
		rd(s, INFRA, 0x710), rd(s, INFRA, 0x724),
		rd(s, INFRA, 0x2d0), rd(s, INFRA, 0x2ec), rd(s, INFRA, 0x720));
}

static bool resource_is(struct device_node *np, unsigned int addr, unsigned int size)
{
	struct resource r;

	return np && of_device_is_available(np) &&
	       !of_address_to_resource(np, 0, &r) && r.start == addr &&
	       resource_size(&r) == size;
}

/* Refuse an existing CCF owner, including providers added after module load. */
static int sen_clocks(void)
{
	static const struct {
		const char *name, *compat;
		unsigned int id, start, size;
	} spec[] = {
		{ "SCP_SYS_MDP", "mediatek,scpsys", 19, 0x10001000, 0x1000 },
		{ "SCP_SYS_CAM", "mediatek,scpsys", 23, 0x10001000, 0x1000 },
		{ "CAMSYS_SENINF_CGPDN", "mediatek,camsys", 8, CAM_BASE, 0x10000 },
		{ "TOP_MUX_SENINF", "mediatek,topckgen", 43, 0x10000000, 0x1000 },
		{ "TOP_MUX_SENINF1", "mediatek,topckgen", 44, 0x10000000, 0x1000 },
		{ "TOP_MUX_SENINF2", "mediatek,topckgen", 45, 0x10000000, 0x1000 },
		{ "TOP_MUX_SENINF3", "mediatek,topckgen", 46, 0x10000000, 0x1000 },
	};
	struct device_node *np = of_find_node_by_path("/seninf_top@1a004000");
	int ret = -EINVAL;
	unsigned int i;

	if (!resource_is(np, SEN_BASE, 0x1000) ||
	    !of_device_is_compatible(np, "mediatek,seninf_top"))
		goto done;
	for (i = 0; i < ARRAY_SIZE(spec); i++) {
		struct of_phandle_args c;
		struct clk *clk;
		int idx = of_property_match_string(np, "clock-names", spec[i].name);

		if (idx < 0 || of_parse_phandle_with_args(np, "clocks", "#clock-cells", idx, &c))
			goto done;
		if (c.args_count != 1 || c.args[0] != spec[i].id ||
		    !resource_is(c.np, spec[i].start, spec[i].size) ||
		    !of_device_is_compatible(c.np, spec[i].compat)) {
			of_node_put(c.np);
			goto done;
		}
		clk = of_clk_get_from_provider(&c);
		of_node_put(c.np);
		if (!IS_ERR(clk)) {
			clk_put(clk);
			ret = -EBUSY;
			goto done;
		}
		if (PTR_ERR(clk) != -ENOENT && !(i == 2 && PTR_ERR(clk) == -EPROBE_DEFER)) {
			ret = PTR_ERR(clk);
			pr_err("clock %s failed: %d\n", spec[i].name, ret);
			goto done;
		}
	}
	ret = 0;
done:
	of_node_put(np);
	return ret;
}

static void sen_unmap(struct sen *s)
{
	unsigned int i;

	if (s->wake)
		wakeup_source_unregister(s->wake);
	for (i = 0; i < NBLOCKS; i++)
		if (s->base[i])
			iounmap(s->base[i]);
	if (s->sen_region)
		release_mem_region(SEN_BASE, SEN_LEN);
	if (s->cg_region)
		release_mem_region(CAM_BASE, 0x1000);
}

static int sen_map(struct sen *s, bool need_bus)
{
	static const struct {
		const char *path, *compat;
		unsigned int start, size;
	} maps[] = {
		[SPM] = { "/sleep@10006000", "mediatek,sleep", 0x10006000, 0x1000 },
		[TOP] = { "/topckgen@10000000", "mediatek,topckgen", 0x10000000, 0x1000 },
		[INFRA] = { "/infracfg_ao@10001000", "mediatek,infracfg_ao", 0x10001000, 0x1000 },
		[PLL] = { "/apmixed@1000c000", "mediatek,apmixed", 0x1000c000, 0xe00 },
		[CG] = { "/camsys@1a000000", "mediatek,camsys", CAM_BASE, 0x10000 },
	};
	unsigned int i;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885") || PAGE_SIZE != 4096)
		return -ENODEV;
	ret = sen_clocks();
	if (ret)
		return ret;
	for (i = 0; i < ARRAY_SIZE(maps); i++) {
		struct device_node *np = of_find_node_by_path(maps[i].path);
		bool ok = resource_is(np, maps[i].start, maps[i].size) &&
			  of_device_is_compatible(np, maps[i].compat);

		of_node_put(np);
		if (!ok)
			return -EINVAL;
		if (i == CG)
			continue;
		s->base[i] = ioremap(maps[i].start, maps[i].size);
		if (!s->base[i])
			return -ENOMEM;
	}
	for (i = 0; i < 8; i++) {
		struct device_node *np;
		char name[32];
		bool ok;

		snprintf(name, sizeof(name), "mediatek,seninf%u", i + 1);
		np = of_find_compatible_node(NULL, NULL, name);
		ok = resource_is(np, SEN_BASE + i * 4096, 4096);
		of_node_put(np);
		if (!ok)
			return -EINVAL;
	}
	/* This also prevents another copy of the diagnostic or HAL module
	 * from switching CAM while the first driver holds the aperture.
	 */
	if (!request_mem_region(CAM_BASE, 0x1000, KBUILD_MODNAME))
		return -EBUSY;
	s->cg_region = true;
	if (!request_mem_region(SEN_BASE, SEN_LEN, KBUILD_MODNAME))
		return -EBUSY;
	s->sen_region = true;
	if (need_bus) {
		s->base[CG] = ioremap(CAM_BASE, 4096);
		s->base[SEN] = ioremap(SEN_BASE, 4096);
		if (!s->base[CG] || !s->base[SEN])
			return -ENOMEM;
	}
	s->wake = wakeup_source_register(NULL, KBUILD_MODNAME);
	return s->wake ? 0 : -ENOMEM;
}
#endif
