/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SCP_INSPECT_H
#define J10_SCP_INSPECT_H

struct j10_snapshot {
	int share, firmware, mmio, irqs;
	int ref, top, meter, analog, gpio, pmic;
	u32 selector, control, vreq;
	struct j10_pmic_snapshot supply;
};

static int inspect_mmio(struct platform_device *pdev)
{
	unsigned int i;
	char name[24];

	if (!j10_resource(pdev, "scp_sram_base", 0x10500000, SCP_TCM_BYTES) ||
	    !j10_resource(pdev, "scp_cfgreg", 0x10724000, SZ_4K) ||
	    !j10_resource(pdev, "scp_clkreg", 0x10721000, SZ_4K) ||
	    !j10_resource(pdev, "scp_cfgreg_core0", 0x10730000, SZ_4K) ||
	    !j10_resource(pdev, "scp_cfgreg_core1", 0x10740000, SZ_4K))
		return -EINVAL;
	for (i = 1; i <= 4; i++) {
		u32 base = 0x107fb000 + i * SZ_4K;

		snprintf(name, sizeof(name), "mbox%u_base", i);
		if (!j10_resource(pdev, name, base, 256))
			return -EINVAL;
		snprintf(name, sizeof(name), "mbox%u_set", i);
		if (!j10_resource(pdev, name, base + 0x100, 4))
			return -EINVAL;
		snprintf(name, sizeof(name), "mbox%u_clr", i);
		if (!j10_resource(pdev, name, base + 0x10c, 4))
			return -EINVAL;
	}
	return 0;
}

/* Check the DT only. Do not allocate IRQ descriptors or request an interrupt. */
static int inspect_irqs(struct device_node *np)
{
	static const char * const names[] = {
		"ipc0", "ipc1", "mbox0", "mbox1", "mbox2", "mbox3", "mbox4",
	};
	u32 lines[3 * ARRAY_SIZE(names)];
	int i;

	if (of_property_count_u32_elems(np, "interrupts") != ARRAY_SIZE(lines) ||
	    of_property_read_u32_array(np, "interrupts", lines, ARRAY_SIZE(lines)) ||
	    of_property_count_strings(np, "interrupt-names") != ARRAY_SIZE(names))
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(names); i++)
		if (of_property_match_string(np, "interrupt-names", names[i]) != i ||
		    lines[3 * i] || lines[3 * i + 1] != 0x1b2 + i || lines[3 * i + 2] != 4)
			return -EINVAL;
	return 0;
}

static int inspect_gpio(u32 *vreq)
{
	struct device_node *np __free(device_node) = of_find_node_by_path(J10_SCP_GPIO);
	void __iomem *base;

	if (j10_window(np, 0x10005000, SZ_4K) ||
	    !of_device_is_compatible(np, "mediatek,gpio"))
		return -ENODEV;
	base = of_iomap(np, 0);
	if (!base)
		return -ENOMEM;
	*vreq = j10_vreq_mode(base);
	iounmap(base);
	return *vreq == 1 ? 0 : -EHOSTDOWN;
}

static void inspect_clocks(struct j10_snapshot *s)
{
	struct device_node *top __free(device_node) = of_find_node_by_path(J10_SCP_TOP);
	struct device_node *dvfs __free(device_node) = of_find_node_by_path("/scp_dvfs");
	struct device_node *ana __free(device_node) = of_find_node_by_path(J10_SCP_APMIXED);
	void __iomem *base;

	s->analog = j10_window(ana, 0x1000c000, J10_SCP_APMIXED_SIZE);
	if (!s->analog && !of_device_is_compatible(ana, "mediatek,apmixed"))
		s->analog = -ENODEV;
	s->ref = j10_ref_check(top, dvfs);
	if (j10_window(top, 0x10000000, SZ_4K) ||
	    !of_device_is_compatible(top, "mediatek,topckgen")) {
		s->top = s->meter = -ENODEV;
		return;
	}
	base = of_iomap(top, 0);
	if (!base) {
		s->top = s->meter = -ENOMEM;
		return;
	}
	s->selector = readl(base + CLK_CFG_0);
	s->control = readl(base + SCP_FM_CTRL);
	iounmap(base);
	s->top = s->selector & SCP_MUX_SEL ? -EHOSTDOWN : 0;
	s->meter = s->control ? -EBUSY : 0;
}

static inline void inspect_board(struct platform_device *pdev, struct j10_snapshot *s)
{
	struct reserved_mem *share = NULL;
	u32 firmware;

	s->share = j10_scp_share(&share);
	s->firmware = j10_firmware(share ? share->base : 0, &firmware);
	s->mmio = inspect_mmio(pdev);
	s->irqs = inspect_irqs(pdev->dev.of_node);
	inspect_clocks(s);
	s->gpio = inspect_gpio(&s->vreq);
}
#endif
