/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef J10_SCP_POWER_H
#define J10_SCP_POWER_H

/* J10 SCP_VOW_LOW_POWER_MODE selects pmic_buck_vgpu11_lp(SRCLKEN11,
 * 0, 1, HW_LP). This is independent of the normal VGPU11 regulator.
 */
#define J10_OP_MODE 0x15a0
#define J10_OP_EN 0x1594
#define J10_OP_CFG 0x159a
#define J10_SRCLKEN11 BIT(11)
#define J10_SSHUB_UV 575000
#define J10_SSHUB_SEL 28

struct j10_supply {
	struct regulator *rail;
	struct regmap *map;
	u32 chip, mode, en, cfg;
	int old_uv;
	bool selected, enabled;
	unsigned int changed;
};

static int j10_supply_idle(struct regmap *map)
{
	struct j10_pmic_snapshot raw;
	int ret = j10_pmic_read(map, &raw);

	if (ret)
		return ret;
	return (raw.buck & BIT(0)) || (raw.sram & BIT(0)) || (raw.mode & BIT(2)) ?
		-EBUSY : 0;
}

static int j10_op_bit(struct regmap *map, u32 reg, u32 value)
{
	u32 actual;
	int ret;

	ret = regmap_update_bits(map, reg, J10_SRCLKEN11, value & J10_SRCLKEN11);
	if (!ret)
		ret = regmap_read(map, reg, &actual);
	if (ret)
		return ret;
	return (actual ^ value) & J10_SRCLKEN11 ? -EIO : 0;
}

static int j10_voltage(struct j10_supply *s, int uv)
{
	int ret = regulator_set_voltage(s->rail, uv, uv);

	if (ret)
		return ret;
	/* MT6359P v1 pmic_scp_set_regulator checks after 220 us. */
	usleep_range(220, 300);
	ret = regulator_get_voltage(s->rail);
	return ret == uv ? 0 : (ret < 0 ? ret : -EIO);
}

static int j10_supply_off(struct j10_supply *s)
{
	struct j10_pmic_snapshot after;
	int ret, status = 0;

	if (!s->selected)
		return 0;
	if (s->enabled) {
		ret = regulator_disable(s->rail);
		if (ret)
			return ret;
		s->enabled = false;
	}
	/* Never lower a live request or change the mode of a live consumer. */
	ret = j10_pmic_read(s->map, &after);
	if (ret || (after.buck & BIT(0)) || regulator_is_enabled(s->rail) != 0)
		return ret ?: -EBUSY;
	if (s->changed >= 3)
		status = j10_op_bit(s->map, J10_OP_CFG, s->cfg);
	if (s->changed >= 2) {
		ret = j10_op_bit(s->map, J10_OP_EN, s->en);
		status = status ?: ret;
	}
	if (s->changed >= 1) {
		ret = j10_op_bit(s->map, J10_OP_MODE, s->mode);
		status = status ?: ret;
	}
	ret = j10_voltage(s, s->old_uv);
	if (!status && !ret) {
		s->changed = 0;
		s->selected = false;
	}
	return status ?: ret;
}

/* Require exclusive regulator ownership and a disabled request. Leave
 * VSRAM_OTHERS and PMRC untouched. Their stock states are prerequisites.
 * On every exit, including partial failure, the owner calls j10_supply_off.
 */
static int j10_supply_on(struct j10_supply *s, struct j10_pmic_snapshot *raw)
{
	unsigned int step;
	int ret;

	ret = regmap_read(s->map, MT6359P_HWCID, &s->chip);
	if (ret)
		return ret;
	if (s->chip < MT6359P_CHIP_VER || (s->chip >> 8) != 0x59)
		return -ENODEV;
	ret = j10_pmic_read(s->map, raw);
	if (!ret)
		ret = regmap_read(s->map, J10_OP_MODE, &s->mode);
	if (!ret)
		ret = regmap_read(s->map, J10_OP_EN, &s->en);
	if (!ret)
		ret = regmap_read(s->map, J10_OP_CFG, &s->cfg);
	if (ret)
		return ret;
	if ((raw->buck & BIT(0)) || (raw->sram & BIT(0)) || (raw->mode & BIT(2)) ||
	    ((s->en & J10_SRCLKEN11) && ((s->mode & J10_SRCLKEN11) ||
					 !(s->cfg & J10_SRCLKEN11))))
		return -EBUSY;
	ret = regulator_is_enabled(s->rail);
	if (ret)
		return ret < 0 ? ret : -EBUSY;
	step = (raw->buck >> 4) & 0x7f;
	s->old_uv = regulator_get_voltage(s->rail);
	if (s->old_uv < 0)
		return s->old_uv;
	if (s->old_uv != 400000 + 6250 * (int)step ||
	    regulator_list_voltage(s->rail, J10_SSHUB_SEL) != J10_SSHUB_UV)
		return -ERANGE;

	s->selected = true;
	ret = j10_voltage(s, J10_SSHUB_UV);
	if (!ret)
		ret = j10_pmic_read(s->map, raw);
	if (ret)
		return ret;
	if ((raw->buck & (GENMASK(10, 4) | 1)) != (J10_SSHUB_SEL << 4))
		return -EIO;
	s->changed = 1;
	ret = j10_op_bit(s->map, J10_OP_MODE, 0);
	if (!ret) {
		s->changed = 2;
		ret = j10_op_bit(s->map, J10_OP_EN, J10_SRCLKEN11);
	}
	if (!ret) {
		s->changed = 3;
		ret = j10_op_bit(s->map, J10_OP_CFG, J10_SRCLKEN11);
	}
	if (ret)
		return ret;
	ret = regulator_enable(s->rail);
	if (ret)
		return ret;
	s->enabled = true;
	return j10_pmic_check(s->map, raw);
}
#endif
