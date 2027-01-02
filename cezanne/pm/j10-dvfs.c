// SPDX-License-Identifier: GPL-2.0-only
/* MT6885T cpufreq_v1 static tables. No clock, SRAM or IPI access. */
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/unaligned.h>

#include "j10-6885t.h"
#include "j10-dvfs.h"

static int j10_dvfsp_check(void)
{
	struct device_node *np;
	struct resource r;
	u32 state, change;
	int ret = -ENODEV;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return ret;

	np = of_find_node_by_path("/dvfsp@0011bc00");
	if (!np || !of_device_is_available(np) ||
	    !of_device_is_compatible(np, "mediatek,mt6885-dvfsp"))
		goto out;
	ret = of_address_to_resource(np, 1, &r);
	if (ret)
		goto out;
	if (!(r.flags & IORESOURCE_MEM) ||
	    (r.flags & (IORESOURCE_DISABLED | IORESOURCE_UNSET)) ||
	    r.start != 0x11bc00 || resource_size(&r) != 0x1400 ||
	    of_property_read_u32(np, "state", &state) || state != 1 ||
	    of_property_read_u32(np, "change_flag", &change) || change)
		ret = -EINVAL;
out:
	of_node_put(np);
	return ret;
}

static int j10_bin_check(void)
{
	struct device_node *np = of_find_node_by_path("/chosen");
	const u8 *tag;
	int len, ret = -EINVAL;

	if (!np)
		return -ENODEV;

	/* LK passes a little-endian word count followed by that many words.
	 * The CPU bin is the low byte of data[7], not a big-endian DT cell.
	 */
	tag = of_get_property(np, "atag,devinfo", &len);
	if (tag && len >= (int)(9 * sizeof(u32)) && !(len % sizeof(u32)) &&
	    get_unaligned_le32(tag) == len / sizeof(u32) - 1)
		ret = tag[8 * sizeof(u32)] == 0x10 ? 0 : -ENODEV;
	of_node_put(np);
	return ret;
}

int j10_dvfs_prepare(struct j10_dvfs_tables *tables)
{
	unsigned int d, i;
	int ret;

	if (!tables)
		return -EINVAL;
	memset(tables, 0, sizeof(*tables));
	ret = j10_dvfsp_check();
	if (ret)
		return ret;
	ret = j10_bin_check();
	if (ret)
		return ret;

	for (d = 0; d < ARRAY_SIZE(j10_6885t_opp); ++d) {
		for (i = 0; i < ARRAY_SIZE(j10_6885t_opp[d]); ++i) {
			const struct j10_opp *opp = &j10_6885t_opp[d][i];

			tables->pvt[d][i] = (opp->vproc << 16) | opp->mhz;
			tables->pvt[d][i + 16] = (opp->clk_div << 16) | opp->post_div;
		}
	}
	for (d = 0; d < ARRAY_SIZE(tables->pvt); ++d)
		tables->pvt[d][32] = ~0U;
	memcpy(tables->cci, j10_6885t_cci, sizeof(tables->cci));
	return 0;
}
EXPORT_SYMBOL_GPL(j10_dvfs_prepare);

/* These IDs are specific to the J10 non-MSSV MCUPM firmware. */
#define J10_INIT_PTBL	0U
#define J10_INIT	1U
#define J10_INIT_VOLT	6U
#define J10_LOG_START	0x3d0U
#define J10_LOG_SIZE	20U
#define J10_LOG_ENTRIES	150U
#define J10_MAX_FETCH	80U

static int j10_rail_check(const struct j10_rail *a, const struct j10_rail *b)
{
	if (a->enabled != 1 || a->on != 1 || b->enabled != 1 || b->on != 1)
		return -ENODATA;
	if (a->uv <= 0 || b->uv <= 0)
		return -ENODATA;
	if (a->uv != b->uv)
		return -EAGAIN;
	if (a->uv < 600000 || a->uv > 1120000 || a->uv % 6250)
		return -ERANGE;
	return 0;
}

static int j10_pair_check(const struct j10_rail *p, const struct j10_rail *s)
{
	/* Non-hybrid voltage target clamping does not apply to telemetry. */
	if (s->uv < p->uv || s->uv - p->uv > 250000)
		return -ERANGE;
	return 0;
}

int j10_dvfs_v1_plan(const struct j10_rails *first,
		     const struct j10_rails *second, struct j10_v1_plan *plan)
{
	unsigned int i;
	int ret;

	if (!plan)
		return -EINVAL;
	/* Zero is a valid command. Leave an invalid sentinel on every error. */
	memset(plan, 0xff, sizeof(*plan));
	if (!first || !second || first == second)
		return -EINVAL;
	ret = j10_dvfsp_check();
	if (!ret)
		ret = j10_bin_check();
	if (!ret)
		ret = j10_rail_check(&first->proc1, &second->proc1);
	if (!ret)
		ret = j10_rail_check(&first->sram1, &second->sram1);
	if (!ret)
		ret = j10_rail_check(&first->proc2, &second->proc2);
	if (!ret)
		ret = j10_rail_check(&first->sram2, &second->sram2);
	if (!ret)
		ret = j10_pair_check(&first->proc1, &first->sram1);
	if (!ret)
		ret = j10_pair_check(&first->proc2, &first->sram2);
	if (ret)
		return ret;

	memset(plan, 0, sizeof(*plan));
	plan->ptbl[0] = J10_INIT_PTBL;
	for (i = 0; i < ARRAY_SIZE(plan->voltage); ++i) {
		/* LL and CCI share the PROC2 supplies. */
		plan->voltage[i][0] = J10_INIT_VOLT;
		plan->voltage[i][1] = i;
		plan->voltage[i][2] = (i == 1 ? first->proc1.uv : first->proc2.uv) / 10;
		plan->voltage[i][3] = (i == 1 ? first->sram1.uv : first->sram2.uv) / 10;
	}
	plan->init[0] = J10_INIT;
	plan->init[1] = 2;
	return 0;
}
EXPORT_SYMBOL_GPL(j10_dvfs_v1_plan);

int j10_dvfs_v1_log_count(const u32 *packet, unsigned int words)
{
	u32 start, end, count;

	if (!packet || words != 4)
		return -EINVAL;
	/* Subtract before the limit check. Offsets below the start wrap to
	 * large unsigned values and are rejected before computing an index.
	 */
	start = packet[0] - J10_LOG_START;
	end = packet[1] - J10_LOG_START;
	if (start >= J10_LOG_ENTRIES * J10_LOG_SIZE ||
	    end >= J10_LOG_ENTRIES * J10_LOG_SIZE ||
	    start % J10_LOG_SIZE || end % J10_LOG_SIZE)
		return -EPROTO;
	count = (end / J10_LOG_SIZE + J10_LOG_ENTRIES -
		 start / J10_LOG_SIZE) % J10_LOG_ENTRIES;
	if (count > J10_MAX_FETCH)
		return -EOVERFLOW;
	return count;
}
EXPORT_SYMBOL_GPL(j10_dvfs_v1_log_count);

static int j10_profile(char *buf, const struct kernel_param *kp)
{
	static const char * const domains[] = { "LL", "L", "CCI" };
	struct j10_dvfs_tables tables;
	unsigned int d, i;
	int len = j10_dvfs_prepare(&tables);

	if (len)
		return len;
	len = sysfs_emit_at(buf, 0, "MT6885T level=2 nominal_khz\n");
	for (d = 0; d < ARRAY_SIZE(domains); ++d) {
		len += sysfs_emit_at(buf, len, "%s", domains[d]);
		for (i = 0; i < 16; ++i)
			len += sysfs_emit_at(buf, len, " %u",
					     (tables.pvt[d][i] & 0xffff) * 1000U);
		len += sysfs_emit_at(buf, len, "\n");
	}
	return len;
}

static int j10_reject_set(const char *value, const struct kernel_param *kp)
{
	return -EPERM;
}

static const struct kernel_param_ops j10_profile_ops = {
	.set = j10_reject_set,
	.get = j10_profile,
};
module_param_cb(profile, &j10_profile_ops, NULL, 0400);
MODULE_PARM_DESC(profile, "Stock nominal CPU and CCI rates for this LK bin");

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885T cpufreq_v1 table preparation");
