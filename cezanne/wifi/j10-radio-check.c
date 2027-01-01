// SPDX-License-Identifier: GPL-2.0-only
/* Compare the J10 CCCI and DT resource descriptions before radio startup.
 * No MMIO, mappings, shared payload access, clock votes or regulator changes.
 */
#define pr_fmt(fmt) "j10-radio: " fmt
#include <linux/clk.h>
#include <linux/module.h>
#include <linux/of_platform.h>
#include <linux/of_reserved_mem.h>
#include <linux/overflow.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include "ccci_util/ccci_util_j10.h"
#include "eccci/fsm/ap_md_mem.h"

struct span {
	phys_addr_t base;
	phys_addr_t size;
};

static unsigned int missing;
module_param(missing, uint, 0444);
MODULE_PARM_DESC(missing, "Supply 0-4, clock 5, PMIC 6, CONSYS 7, WLAN 8, C 9, NC 10, MCIF 11, proxy 12, overlap 13, PMIC LDO reads 14");

static bool mpu_bound;
module_param(mpu_bound, bool, 0444);
MODULE_PARM_DESC(mpu_bound, "Driver binding only. Gives no information about EMI policy");

static bool __init bound(struct device_node *node)
{
	struct platform_device *pdev = node ? of_find_device_by_node(node) : NULL;
	bool ok = pdev && device_is_bound(&pdev->dev);

	if (pdev)
		put_device(&pdev->dev);
	of_node_put(node);
	return ok;
}

/* MT6359P LDO configuration registers from the J10 4.14 register map.
 * Read the ordinary CON0/CON1, OP_EN and OP_CFG registers only. The
 * adjacent SET/CLR aliases and interrupt status registers are excluded.
 */
static bool __init check_ldos(struct device_node *np)
{
	static const struct {
		const char *name;
		unsigned int con0;
	} rails[] = {
		{"vcn18", 0x1c2e}, {"vcn13", 0x1c1c},
		{"vcn33_1", 0x1be2}, {"vcn33_2", 0x1c08},
	};
	struct device_node *node = of_parse_phandle(np, "pmic", 0);
	struct platform_device *pmic;
	struct regmap *map;
	unsigned int i;
	bool valid = false;

	if (!node)
		return false;
	if (!of_device_is_compatible(node, "mediatek,mt6359-pmic") ||
	    !of_node_name_eq(node, "mt6359-pmic")) {
		of_node_put(node);
		return false;
	}
	pmic = of_find_device_by_node(node);
	of_node_put(node);
	if (!pmic)
		return false;
	if (!device_is_bound(&pmic->dev) || !pmic->dev.parent ||
	    !device_is_bound(pmic->dev.parent))
		goto out;
	map = dev_get_regmap(pmic->dev.parent, NULL);
	if (IS_ERR_OR_NULL(map))
		goto out;

	for (i = 0; i < ARRAY_SIZE(rails); i++) {
		unsigned int base = rails[i].con0;
		unsigned int con0, con1, en, cfg;
		int ret;

		ret = regmap_read(map, base, &con0);
		if (!ret)
			ret = regmap_read(map, base + 0x02, &con1);
		if (!ret)
			ret = regmap_read(map, base + 0x06, &en);
		if (!ret)
			ret = regmap_read(map, base + 0x0c, &cfg);
		if (ret) {
			pr_info("ldo=%s read error=%d\n", rails[i].name, ret);
			goto out;
		}
		pr_info("ldo=%s sw_lp=%u mode0=%u op_en=%#x op_cfg=%#x\n",
			rails[i].name, !!(con0 & BIT(1)), !!(con1 & BIT(10)),
			en & 0xffff, cfg & 0xffff);
	}
	valid = true;
out:
	put_device(&pmic->dev);
	return valid;
}

static void __init check_power(struct platform_device *pdev)
{
	static const struct {
		const char *name;
		int uv;
	} supplies[] = {
		{"vcn13", 1300000}, {"vcn18", 1800000}, {"vcn33_1_bt", 3300000},
		{"vcn33_1_wifi", 3300000}, {"vcn33_2_wifi", 3300000},
	};
	struct device_node *np = pdev->dev.of_node;
	struct clk *clk;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(supplies); i++) {
		const char *name = supplies[i].name;
		struct regulator *reg;
		char prop[40];
		int on, supported, uv;

		snprintf(prop, sizeof(prop), "%s-supply", name);
		if (!of_property_present(np, prop)) {
			missing |= BIT(i);
			pr_info("%s missing supply binding\n", name);
			continue;
		}
		reg = regulator_get_optional(&pdev->dev, name);
		if (IS_ERR(reg)) {
			missing |= BIT(i);
			pr_info("%s unavailable err=%ld\n", name, PTR_ERR(reg));
			continue;
		}
		on = regulator_is_enabled(reg);
		uv = regulator_get_voltage(reg);
		supported = regulator_is_supported_voltage(reg, supplies[i].uv, supplies[i].uv);
		regulator_put(reg);
		pr_info("%s enabled=%d selector_uv=%d target_uv=%d supported=%d\n",
			name, on, uv, supplies[i].uv, supported);
		if (on < 0 || supported <= 0 || (on && uv <= 0))
			missing |= BIT(i);
	}

	clk = of_clk_get_by_name(np, "conn");
	if (IS_ERR(clk)) {
		missing |= BIT(5);
		pr_info("conn clock err=%ld\n", PTR_ERR(clk));
	} else {
		clk_put(clk);
	}
	if (!bound(of_parse_phandle(np, "pmic", 0)))
		missing |= BIT(6);
	else if (!check_ldos(np))
		missing |= BIT(14);
	mpu_bound = bound(of_find_compatible_node(NULL, NULL, "mediatek,mt6885-emimpu"));
}

static bool __init valid_span(struct span s)
{
	phys_addr_t end;

	return s.base && s.size && !check_add_overflow(s.base, s.size, &end);
}

static bool __init pool(struct device_node *np, struct span *s,
			phys_addr_t size, unsigned long align)
{
	struct device_node *node = np ? of_parse_phandle(np, "memory-region", 0) : NULL;
	struct reserved_mem *mem = node ? of_reserved_mem_lookup(node) : NULL;
	bool ok = false;

	if (mem) {
		*s = (struct span){mem->base, mem->size};
		ok = valid_span(*s) && s->size == size && IS_ALIGNED(s->base, align) &&
		     of_property_read_bool(node, "no-map") &&
		     !of_property_read_bool(node, "reusable");
	}
	of_node_put(node);
	return ok;
}

static bool __init check_window(enum SMEM_USER_ID id, struct span bank, u32 md,
				u32 offset, u32 length)
{
	struct ccci_smem_region *r = ccci_md_get_smem_by_user_id(id);
	void __iomem *virt = NULL;
	phys_addr_t addr = 0, exported;
	bool mcif = id == SMEM_USER_RAW_MD_CONSYS;
	u32 md_addr = 0, size;
	int bytes = 0;
	bool ok;

	size = mtk_ccci_get_smem_by_id(id, &virt, &addr, &md_addr);
	exported = get_smem_phy_start_addr(MD_SYS1, id, &bytes);
	ok = valid_span(bank) && offset <= bank.size && length <= bank.size - offset &&
	     size == length && addr == bank.base + offset && md_addr == md + offset &&
	     exported == addr && bytes == length && r && r->id == id &&
	     r->offset == offset && r->size == length && r->base_md_view_phy == md_addr &&
	     r->base_ap_view_phy == addr && r->base_ap_view_vir == virt;
	if (mcif)
		ok = ok && !virt && r->flag == (SMF_NCLR_FIRST | SMF_NO_REMAP);
	else
		ok = ok && !IS_ERR_OR_NULL(virt) && !(r->flag & SMF_NO_REMAP);

	pr_info("%s size=%#x md=%#x mapped=%u export_matches=%u valid=%u\n",
		mcif ? "MCIF" : "proxy", size, md_addr, !!virt,
		!!size && bytes == size && exported == addr, ok);
	return ok;
}

static void __init check_memory(struct device_node *np)
{
	struct device_node *wifi = of_find_node_by_path("/wifi@18000000");
	struct span mem[4] = {};
	phys_addr_t c = 0, nc = 0;
	u32 c_md = 0, nc_md = 0, c_len, nc_len;
	unsigned int i, j;

	if (!pool(np, &mem[0], 0x450000, SZ_1M))
		missing |= BIT(7);
	if (!pool(wifi, &mem[1], 0xf20000, SZ_16M))
		missing |= BIT(8);
	of_node_put(wifi);

	c_len = mtk_ccci_get_md_c_smem_inf(NULL, &c, &c_md);
	nc_len = mtk_ccci_get_md_nc_smem_inf(NULL, &nc, &nc_md);
	mem[2] = (struct span){c, c_len};
	mem[3] = (struct span){nc, nc_len};
	if (c_len != 0x4960000 || c_md != 0x48000000 ||
	    !j10_md_reserved("ap_md_c_smem", c, c_len))
		missing |= BIT(9);
	if (nc_len != 0x1800000 || nc_md != 0x40000000 ||
	    !j10_md_reserved("ap_md_nc_smem", nc, nc_len))
		missing |= BIT(10);
	if (!check_window(SMEM_USER_RAW_MD_CONSYS, mem[2], 0x48000000, 0, 0x180000))
		missing |= BIT(11);
	if (!check_window(SMEM_USER_MD_WIFI_PROXY, mem[3], 0x40000000, SZ_1M, SZ_32K))
		missing |= BIT(12);

	for (i = 0; i < ARRAY_SIZE(mem); i++) {
		if (!valid_span(mem[i])) {
			missing |= BIT(7 + i);
			continue;
		}
		for (j = 0; j < i; j++)
			if (valid_span(mem[j]) && mem[i].base < mem[j].base + mem[j].size &&
			    mem[j].base < mem[i].base + mem[i].size)
				missing |= BIT(13);
	}
	pr_info("pools consys=%pa wlan=%pa C=%#x NC=%#x\n",
		&mem[0].size, &mem[1].size, c_len, nc_len);
}

static int __init j10_radio_check(void)
{
	struct device_node *np;
	struct platform_device *pdev;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	np = of_find_compatible_node(NULL, NULL, "mediatek,mt6885-consys");
	if (!np)
		return -ENODEV;
	pdev = of_find_device_by_node(np);
	of_node_put(np);
	if (!pdev)
		return -ENODEV;
	if (device_is_bound(&pdev->dev)) {
		put_device(&pdev->dev);
		return -EBUSY;
	}
	check_power(pdev);
	check_memory(pdev->dev.of_node);
	put_device(&pdev->dev);
	pr_info("missing=%#x mpu_bound=%u policy=unchecked\n", missing, mpu_bound);
	return 0;
}

static void __exit j10_radio_exit(void) {}
module_init(j10_radio_check);
module_exit(j10_radio_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("J10 read-only connectivity supply and CCCI resource checks");
