// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2021 MediaTek Inc.
 */

#include <linux/devm-helpers.h>
#include <linux/i2c.h>
#include <linux/iio/consumer.h>
#include <linux/init.h>
#include <linux/interrupt.h>
#include <linux/kernel.h>
#include <linux/linear_range.h>
#include <linux/module.h>
#include <linux/phy/phy.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/property.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>

#define MT6360_PMU_CHG_CTRL1	0x311
#define MT6360_PMU_CHG_CTRL2	0x312
#define MT6360_PMU_CHG_CTRL3	0x313
#define MT6360_PMU_CHG_CTRL4	0x314
#define MT6360_PMU_CHG_CTRL5	0x315
#define MT6360_PMU_CHG_CTRL6	0x316
#define MT6360_PMU_CHG_CTRL7	0x317
#define MT6360_PMU_CHG_CTRL8	0x318
#define MT6360_PMU_CHG_CTRL9	0x319
#define MT6360_PMU_CHG_CTRL10	0x31A
#define MT6360_PMU_DEVICE_TYPE	0x322
#define MT6360_PMU_USB_STATUS1	0x327
#define MT6360_PMU_CHG_STAT	0x34A
#define MT6360_PMU_CHG_CTRL19	0x361
#define MT6360_PMU_CHG_STAT1	0x3E0
#define MT6360_PMU_FOD_STAT	0x3E7

/* MT6360_PMU_CHG_CTRL1 */
#define MT6360_FSLP_SHFT	(3)
#define MT6360_FSLP_MASK	BIT(MT6360_FSLP_SHFT)
#define MT6360_OPA_MODE_SHFT	(0)
#define MT6360_OPA_MODE_MASK	BIT(MT6360_OPA_MODE_SHFT)
/* MT6360_PMU_CHG_CTRL2 */
#define MT6360_CHG_EN_MASK	BIT(0)
#define MT6360_IINLMTSEL_SHFT	(2)
#define MT6360_IINLMTSEL_MASK	GENMASK(3, 2)
/* MT6360_PMU_CHG_CTRL3 */
#define MT6360_IAICR_SHFT	(2)
#define MT6360_IAICR_MASK	GENMASK(7, 2)
#define MT6360_ILIM_EN_MASK	BIT(0)
/* MT6360_PMU_CHG_CTRL4 */
#define MT6360_VOREG_SHFT	(1)
#define MT6360_VOREG_MASK	GENMASK(7, 1)
/* MT6360_PMU_CHG_CTRL5 */
#define MT6360_VOBST_MASK	GENMASK(7, 2)
/* MT6360_PMU_CHG_CTRL6 */
#define MT6360_VMIVR_SHFT      (1)
#define MT6360_VMIVR_MASK      GENMASK(7, 1)
/* MT6360_PMU_CHG_CTRL7 */
#define MT6360_ICHG_SHFT	(2)
#define MT6360_ICHG_MASK	GENMASK(7, 2)
/* MT6360_PMU_CHG_CTRL8 */
#define MT6360_IPREC_SHFT	(0)
#define MT6360_IPREC_MASK	GENMASK(3, 0)
/* MT6360_PMU_CHG_CTRL9 */
#define MT6360_IEOC_SHFT	(4)
#define MT6360_IEOC_MASK	GENMASK(7, 4)
/* MT6360_PMU_CHG_CTRL10 */
#define MT6360_OTG_OC_MASK	GENMASK(3, 0)
/* MT6360_PMU_DEVICE_TYPE */
#define MT6360_USBCHGEN_MASK	BIT(7)
/* MT6360_PMU_USB_STATUS1 */
#define MT6360_USB_STATUS_SHFT	(4)
#define MT6360_USB_STATUS_MASK	GENMASK(6, 4)
/* MT6360_PMU_CHG_STAT */
#define MT6360_CHG_STAT_SHFT	(6)
#define MT6360_CHG_STAT_MASK	GENMASK(7, 6)
#define MT6360_VBAT_LVL_MASK	BIT(5)
/* MT6360_PMU_CHG_CTRL19 */
#define MT6360_VINOVP_SHFT	(5)
#define MT6360_VINOVP_MASK	GENMASK(6, 5)
/* MT6360_PMU_CHG_STAT1 */
#define MT6360_MIVR_EVT_MASK	BIT(6)
#define MT6360_CHG_TREG_MASK	BIT(4)
/* MT6360_PMU_FOD_STAT */
#define MT6360_CHRDET_EXT_MASK	BIT(4)

/* uV */
#define MT6360_VMIVR_MIN	3900000
#define MT6360_VMIVR_MAX	13400000
#define MT6360_VMIVR_STEP	100000
/* uA */
#define MT6360_ICHG_MIN		100000
#define MT6360_ICHG_MAX		5000000
#define MT6360_ICHG_STEP	100000
/* uV */
#define MT6360_VOREG_MIN	3900000
#define MT6360_VOREG_MAX	4710000
#define MT6360_VOREG_STEP	10000
/* uA */
#define MT6360_AICR_MIN		100000
#define MT6360_AICR_MAX		3250000
#define MT6360_AICR_STEP	50000
/* uA */
#define MT6360_IPREC_MIN	100000
#define MT6360_IPREC_MAX	850000
#define MT6360_IPREC_STEP	50000
/* uA */
#define MT6360_IEOC_MIN		100000
#define MT6360_IEOC_MAX		850000
#define MT6360_IEOC_STEP	50000

/* Stock J10 SwitchCharging2 uses these 5 V input ceilings. */
#define J10_USB_UA		500000
#define J10_AC_UA		1500000
#define J10_ICHG_MAX_UA		2000000
#define J10_CV_UV		4450000
#define J10_XM350_STATUS	0x11
#define J10_XM350_PATH		"/i2c9@11CB1000/xmusb350-charger@35"

enum {
	MT6360_RANGE_VMIVR,
	MT6360_RANGE_ICHG,
	MT6360_RANGE_VOREG,
	MT6360_RANGE_AICR,
	MT6360_RANGE_IPREC,
	MT6360_RANGE_IEOC,
	MT6360_RANGE_MAX,
};

#define MT6360_LINEAR_RANGE(idx, _min, _min_sel, _max_sel, _step) \
	[idx] = REGULATOR_LINEAR_RANGE(_min, _min_sel, _max_sel, _step)

static const struct linear_range mt6360_chg_range[MT6360_RANGE_MAX] = {
	MT6360_LINEAR_RANGE(MT6360_RANGE_VMIVR, 3900000, 0, 0x5F, 100000),
	MT6360_LINEAR_RANGE(MT6360_RANGE_ICHG, 100000, 0, 0x31, 100000),
	MT6360_LINEAR_RANGE(MT6360_RANGE_VOREG, 3900000, 0, 0x51, 10000),
	MT6360_LINEAR_RANGE(MT6360_RANGE_AICR, 100000, 0, 0x3F, 50000),
	MT6360_LINEAR_RANGE(MT6360_RANGE_IPREC, 100000, 0, 0x0F, 50000),
	MT6360_LINEAR_RANGE(MT6360_RANGE_IEOC, 100000, 0, 0x0F, 50000),
};

struct mt6360_chg_info {
	struct device *dev;
	struct regmap *regmap;
	struct power_supply_desc psy_desc;
	struct power_supply *psy;
	struct regulator_dev *otg_rdev;
	struct mutex chgdet_lock;
	u32 vinovp;
	bool pwr_rdy;
	bool bc12_en;
	int psy_usb_type;
	struct delayed_work chrdet_work;
	unsigned int retries;
	bool bc12_error;
	bool j10;
	int last_status;
	bool suspended;
	struct iio_channel *vbus, *ibus, *junction;
	struct notifier_block pd_nb;
	bool fixed_pd;
	bool pd_external;
	int pd_owned;
	int contract_ua;
	int user_limit_ua;
	int applied_ua;
	int candidate;
	unsigned long raise_after;
	unsigned long cool_until;
	struct phy *usb2;
	struct delayed_work release_dpdm;
	unsigned long dpdm_until;
};

enum mt6360_iinlmtsel {
	MT6360_IINLMTSEL_AICR_3250 = 0,
	MT6360_IINLMTSEL_CHG_TYPE,
	MT6360_IINLMTSEL_AICR,
	MT6360_IINLMTSEL_LOWER_LEVEL,
};

enum mt6360_pmu_chg_type {
	MT6360_CHG_TYPE_NOVBUS = 0,
	MT6360_CHG_TYPE_UNDER_GOING,
	MT6360_CHG_TYPE_SDP,
	MT6360_CHG_TYPE_SDPNSTD,
	MT6360_CHG_TYPE_DCP,
	MT6360_CHG_TYPE_CDP,
	MT6360_CHG_TYPE_DISABLE_BC12,
	MT6360_CHG_TYPE_MAX,
};

static int mt6360_get_chrdet_ext_stat(struct mt6360_chg_info *mci,
					     bool *pwr_rdy)
{
	int ret;
	unsigned int regval;

	ret = regmap_read(mci->regmap, MT6360_PMU_FOD_STAT, &regval);
	if (ret < 0)
		return ret;
	*pwr_rdy = (regval & MT6360_CHRDET_EXT_MASK) ? true : false;
	return 0;
}

static int mt6360_charger_get_online(struct mt6360_chg_info *mci,
				     union power_supply_propval *val)
{
	int ret;
	bool pwr_rdy;

	ret = mt6360_get_chrdet_ext_stat(mci, &pwr_rdy);
	if (ret < 0)
		return ret;
	val->intval = pwr_rdy ? true : false;
	return 0;
}

/* During an input suspend or an OTG transition CHG_STAT alone may
 * still indicate progress. Use the same enable bits as the J10 PMU.
 */
static int mt6360_j10_charge_enabled(struct mt6360_chg_info *mci)
{
	unsigned int ctrl;
	int ret;

	ret = regmap_read(mci->regmap, MT6360_PMU_CHG_CTRL1, &ctrl);
	if (ret)
		return ret;
	if (ctrl & (MT6360_FSLP_MASK | MT6360_OPA_MODE_MASK))
		return 0;
	ret = regmap_read(mci->regmap, MT6360_PMU_CHG_CTRL2, &ctrl);
	if (ret)
		return ret;
	return !!(ctrl & MT6360_CHG_EN_MASK);
}

static int mt6360_charger_get_status(struct mt6360_chg_info *mci,
				     union power_supply_propval *val)
{
	int status, ret;
	unsigned int regval;
	bool pwr_rdy;

	ret = mt6360_get_chrdet_ext_stat(mci, &pwr_rdy);
	if (ret < 0)
		return ret;
	if (!pwr_rdy) {
		status = POWER_SUPPLY_STATUS_DISCHARGING;
		goto out;
	}

	ret = regmap_read(mci->regmap, MT6360_PMU_CHG_STAT, &regval);
	if (ret < 0)
		return ret;
	regval &= MT6360_CHG_STAT_MASK;
	regval >>= MT6360_CHG_STAT_SHFT;
	switch (regval) {
	case 0x0:
		status = POWER_SUPPLY_STATUS_NOT_CHARGING;
		break;
	case 0x1:
		status = POWER_SUPPLY_STATUS_CHARGING;
		if (mci->j10) {
			ret = mt6360_j10_charge_enabled(mci);
			if (ret < 0)
				return ret;
			if (!ret)
				status = POWER_SUPPLY_STATUS_NOT_CHARGING;
			ret = 0;
		}
		break;
	case 0x2:
		status = POWER_SUPPLY_STATUS_FULL;
		break;
	default:
		if (!mci->j10)
			return -EIO;
		status = POWER_SUPPLY_STATUS_NOT_CHARGING;
	}
out:
	if (!ret)
		val->intval = status;
	return ret;
}

static int mt6360_charger_get_charge_type(struct mt6360_chg_info *mci,
					  union power_supply_propval *val)
{
	int type, ret;
	unsigned int regval;
	u8 chg_stat;

	ret = regmap_read(mci->regmap, MT6360_PMU_CHG_STAT, &regval);
	if (ret < 0)
		return ret;

	chg_stat = (regval & MT6360_CHG_STAT_MASK) >> MT6360_CHG_STAT_SHFT;
	switch (chg_stat) {
	case 0x01: /* Charge in Progress */
		if (regval & MT6360_VBAT_LVL_MASK)
			type = POWER_SUPPLY_CHARGE_TYPE_FAST;
		else
			type = POWER_SUPPLY_CHARGE_TYPE_TRICKLE;
		break;
	case 0x00: /* Not Charging */
	case 0x02: /* Charge Done */
	case 0x03: /* Charge Fault */
	default:
		type = POWER_SUPPLY_CHARGE_TYPE_NONE;
		break;
	}

	val->intval = type;
	return 0;
}

static int mt6360_charger_get_ichg(struct mt6360_chg_info *mci,
				   union power_supply_propval *val)
{
	int ret;
	u32 sel, value;

	ret = regmap_read(mci->regmap, MT6360_PMU_CHG_CTRL7, &sel);
	if (ret < 0)
		return ret;
	sel = (sel & MT6360_ICHG_MASK) >> MT6360_ICHG_SHFT;
	ret = linear_range_get_value(&mt6360_chg_range[MT6360_RANGE_ICHG], sel, &value);
	if (!ret)
		val->intval = value;
	return ret;
}

static int mt6360_charger_get_max_ichg(struct mt6360_chg_info *mci,
				       union power_supply_propval *val)
{
	val->intval = mci->j10 ? J10_ICHG_MAX_UA : MT6360_ICHG_MAX;
	return 0;
}

static int mt6360_charger_get_cv(struct mt6360_chg_info *mci,
				 union power_supply_propval *val)
{
	int ret;
	u32 sel, value;

	ret = regmap_read(mci->regmap, MT6360_PMU_CHG_CTRL4, &sel);
	if (ret < 0)
		return ret;
	sel = (sel & MT6360_VOREG_MASK) >> MT6360_VOREG_SHFT;
	ret = linear_range_get_value(&mt6360_chg_range[MT6360_RANGE_VOREG], sel, &value);
	if (!ret)
		val->intval = value;
	return ret;
}

static int mt6360_charger_get_max_cv(struct mt6360_chg_info *mci,
				     union power_supply_propval *val)
{
	val->intval = mci->j10 ? J10_CV_UV : MT6360_VOREG_MAX;
	return 0;
}

static int mt6360_charger_get_aicr(struct mt6360_chg_info *mci,
				   union power_supply_propval *val)
{
	int ret;
	u32 sel, value;

	ret = regmap_read(mci->regmap, MT6360_PMU_CHG_CTRL3, &sel);
	if (ret < 0)
		return ret;
	sel = (sel & MT6360_IAICR_MASK) >> MT6360_IAICR_SHFT;
	ret = linear_range_get_value(&mt6360_chg_range[MT6360_RANGE_AICR], sel, &value);
	if (!ret)
		val->intval = value;
	return ret;
}

static int mt6360_charger_get_mivr(struct mt6360_chg_info *mci,
				   union power_supply_propval *val)
{
	int ret;
	u32 sel, value;

	ret = regmap_read(mci->regmap, MT6360_PMU_CHG_CTRL6, &sel);
	if (ret < 0)
		return ret;
	sel = (sel & MT6360_VMIVR_MASK) >> MT6360_VMIVR_SHFT;
	ret = linear_range_get_value(&mt6360_chg_range[MT6360_RANGE_VMIVR], sel, &value);
	if (!ret)
		val->intval = value;
	return ret;
}

static int mt6360_charger_get_iprechg(struct mt6360_chg_info *mci,
				      union power_supply_propval *val)
{
	int ret;
	u32 sel, value;

	ret = regmap_read(mci->regmap, MT6360_PMU_CHG_CTRL8, &sel);
	if (ret < 0)
		return ret;
	sel = (sel & MT6360_IPREC_MASK) >> MT6360_IPREC_SHFT;
	ret = linear_range_get_value(&mt6360_chg_range[MT6360_RANGE_IPREC], sel, &value);
	if (!ret)
		val->intval = value;
	return ret;
}

static int mt6360_charger_get_ieoc(struct mt6360_chg_info *mci,
				   union power_supply_propval *val)
{
	int ret;
	u32 sel, value;

	ret = regmap_read(mci->regmap, MT6360_PMU_CHG_CTRL9, &sel);
	if (ret < 0)
		return ret;
	sel = (sel & MT6360_IEOC_MASK) >> MT6360_IEOC_SHFT;
	ret = linear_range_get_value(&mt6360_chg_range[MT6360_RANGE_IEOC], sel, &value);
	if (!ret)
		val->intval = value;
	return ret;
}

static int mt6360_charger_set_online(struct mt6360_chg_info *mci,
				     const union power_supply_propval *val)
{
	u8 force_sleep = val->intval ? 0 : 1;

	return regmap_update_bits(mci->regmap,
				  MT6360_PMU_CHG_CTRL1,
				  MT6360_FSLP_MASK,
				  force_sleep << MT6360_FSLP_SHFT);
}

static int mt6360_charger_set_ichg(struct mt6360_chg_info *mci,
				   const union power_supply_propval *val)
{
	u32 sel;

	linear_range_get_selector_within(&mt6360_chg_range[MT6360_RANGE_ICHG], val->intval, &sel);
	return regmap_update_bits(mci->regmap,
				  MT6360_PMU_CHG_CTRL7,
				  MT6360_ICHG_MASK,
				  sel << MT6360_ICHG_SHFT);
}

static int mt6360_charger_set_cv(struct mt6360_chg_info *mci,
				 const union power_supply_propval *val)
{
	u32 sel;

	linear_range_get_selector_within(&mt6360_chg_range[MT6360_RANGE_VOREG], val->intval, &sel);
	return regmap_update_bits(mci->regmap,
				  MT6360_PMU_CHG_CTRL4,
				  MT6360_VOREG_MASK,
				  sel << MT6360_VOREG_SHFT);
}

static int mt6360_charger_set_aicr(struct mt6360_chg_info *mci,
				   const union power_supply_propval *val)
{
	u32 sel;

	linear_range_get_selector_within(&mt6360_chg_range[MT6360_RANGE_AICR], val->intval, &sel);
	return regmap_update_bits(mci->regmap,
				  MT6360_PMU_CHG_CTRL3,
				  MT6360_IAICR_MASK,
				  sel << MT6360_IAICR_SHFT);
}

static int mt6360_charger_set_mivr(struct mt6360_chg_info *mci,
				   const union power_supply_propval *val)
{
	u32 sel;

	linear_range_get_selector_within(&mt6360_chg_range[MT6360_RANGE_VMIVR], val->intval, &sel);
	return regmap_update_bits(mci->regmap,
				  MT6360_PMU_CHG_CTRL6,
				  MT6360_VMIVR_MASK,
				  sel << MT6360_VMIVR_SHFT);
}

static int mt6360_charger_set_iprechg(struct mt6360_chg_info *mci,
				      const union power_supply_propval *val)
{
	u32 sel;

	linear_range_get_selector_within(&mt6360_chg_range[MT6360_RANGE_IPREC], val->intval, &sel);
	return regmap_update_bits(mci->regmap,
				  MT6360_PMU_CHG_CTRL8,
				  MT6360_IPREC_MASK,
				  sel << MT6360_IPREC_SHFT);
}

static int mt6360_charger_set_ieoc(struct mt6360_chg_info *mci,
				   const union power_supply_propval *val)
{
	u32 sel;

	linear_range_get_selector_within(&mt6360_chg_range[MT6360_RANGE_IEOC], val->intval, &sel);
	return regmap_update_bits(mci->regmap,
				  MT6360_PMU_CHG_CTRL9,
				  MT6360_IEOC_MASK,
				  sel << MT6360_IEOC_SHFT);
}

/*
 * VBUSDIV5 and IBUS are scaled to uV and uA by the MT6360 ADC. IBUS
 * changes scale below 400 mA. Discard a conversion spanning an AICR
 * change or detach. Never block the cable IRQ on this diagnostic read.
 */
static int mt6360_j10_input_sample(struct mt6360_chg_info *mci, bool ibus,
				   union power_supply_propval *val)
{
	struct iio_channel *chan = ibus ? mci->ibus : mci->vbus;
	union power_supply_propval before, after;
	bool online;
	int sample;

	if (!mci->j10 || !chan || READ_ONCE(mci->suspended) ||
	    mt6360_get_chrdet_ext_stat(mci, &online))
		return -ENODATA;
	if (!online) {
		val->intval = 0;
		return 0;
	}
	if (ibus && mt6360_charger_get_aicr(mci, &before))
		return -ENODATA;
	if (iio_read_channel_processed(chan, &sample) || sample < 0 ||
	    READ_ONCE(mci->suspended) ||
	    mt6360_get_chrdet_ext_stat(mci, &online) || !online)
		return -ENODATA;
	if (ibus && (mt6360_charger_get_aicr(mci, &after) ||
		     before.intval != after.intval))
		return -ENODATA;
	val->intval = sample;
	return 0;
}

static int mt6360_charger_get_property(struct power_supply *psy,
				       enum power_supply_property psp,
				       union power_supply_propval *val)
{
	struct mt6360_chg_info *mci = power_supply_get_drvdata(psy);
	int ret = 0;

	if (!mci)
		return -EINVAL;

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		ret = mt6360_charger_get_online(mci, val);
		break;
	case POWER_SUPPLY_PROP_STATUS:
		ret = mt6360_charger_get_status(mci, val);
		break;
	case POWER_SUPPLY_PROP_CHARGE_TYPE:
		ret = mt6360_charger_get_charge_type(mci, val);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		ret = mt6360_charger_get_ichg(mci, val);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
		ret = mt6360_charger_get_max_ichg(mci, val);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
		ret = mt6360_charger_get_cv(mci, val);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX:
		ret = mt6360_charger_get_max_cv(mci, val);
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		return mt6360_j10_input_sample(mci, psp == POWER_SUPPLY_PROP_CURRENT_NOW, val);
	case POWER_SUPPLY_PROP_CURRENT_MAX:
		/* AICR is the programmed USB input ceiling, not battery current. */
		ret = mt6360_charger_get_online(mci, val);
		if (ret || !val->intval)
			break;
		fallthrough;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		ret = mt6360_charger_get_aicr(mci, val);
		break;
	case POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT:
		ret = mt6360_charger_get_mivr(mci, val);
		break;
	case POWER_SUPPLY_PROP_PRECHARGE_CURRENT:
		ret = mt6360_charger_get_iprechg(mci, val);
		break;
	case POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT:
		ret = mt6360_charger_get_ieoc(mci, val);
		break;
	case POWER_SUPPLY_PROP_USB_TYPE:
		val->intval = READ_ONCE(mci->psy_usb_type);
		break;
	default:
		ret = -ENODATA;
	}
	return ret;
}

/*
 * Called with chgdet_lock held, or before exposing the power supply. Never
 * override a stricter limit inherited from the bootloader or another writer.
 */
static int mt6360_j10_apply(struct mt6360_chg_info *mci, int target)
{
	union power_supply_propval val;
	int ret;

	ret = mt6360_charger_get_aicr(mci, &val);
	if (ret)
		return ret;
	if (val.intval < mci->applied_ua)
		mci->user_limit_ua = min(mci->user_limit_ua, val.intval);
	mci->applied_ua = val.intval;
	target = min(target, mci->user_limit_ua);
	target = rounddown(target - MT6360_AICR_MIN, MT6360_AICR_STEP) + MT6360_AICR_MIN;
	if (target == val.intval)
		return 0;

	val.intval = target;
	ret = mt6360_charger_set_aicr(mci, &val);
	if (!ret)
		mci->applied_ua = target;
	return ret;
}

/* J10 has one writer for both BC1.2 and fixed PD. TCPM owns negotiation.
 * The adapter setpoint alone can precede PS_RDY or survive a detach.
 */
static bool j10_pd_ovp(struct mt6360_chg_info *mci)
{
	unsigned int ctrl;

	return mci->fixed_pd && mci->vinovp == 11000000 && mci->junction &&
		mci->vbus && mci->ibus &&
		!regmap_read(mci->regmap, MT6360_PMU_CHG_CTRL19, &ctrl) &&
		(ctrl & MT6360_VINOVP_MASK) == (2 << MT6360_VINOVP_SHFT);
}

/* Return zero only for a plain Type-C source. An incomplete contract or
 * a failed read must not fall through to the higher BC1.2 limit.
 */
static int j10_pd_contract(void)
{
	struct power_supply *pd = power_supply_get_by_name("tcpm-source-psy-5-004e");
	union power_supply_propval val;
	int ua = -ENODATA;

	if (!pd)
		return -ENODEV;
	if (power_supply_get_property(pd, POWER_SUPPLY_PROP_USB_TYPE, &val))
		goto out;
	if (val.intval == POWER_SUPPLY_USB_TYPE_C) {
		ua = 0;
		goto out;
	}
	if (val.intval != POWER_SUPPLY_USB_TYPE_PD ||
	    power_supply_get_property(pd, POWER_SUPPLY_PROP_ONLINE, &val) ||
	    val.intval != 1 ||
	    power_supply_get_property(pd, POWER_SUPPLY_PROP_VOLTAGE_NOW, &val) ||
	    val.intval != 9000000 ||
	    power_supply_get_property(pd, POWER_SUPPLY_PROP_CURRENT_NOW, &val) ||
	    val.intval <= J10_USB_UA)
		goto out;
	ua = min(val.intval, J10_AC_UA);
out:
	power_supply_put(pd);
	return ua;
}

/* The bootloader starts at 500 mA. Remember ownership only while the
 * actual ICHG still matches the last write. Preserve lower external caps.
 */
static int j10_pd_ichg(struct mt6360_chg_info *mci, int target)
{
	union power_supply_propval val;
	int ret;

	if (!mci->fixed_pd || (!mci->pd_owned && target <= J10_USB_UA))
		return 0;
	ret = mt6360_charger_get_ichg(mci, &val);
	if (ret)
		return ret;
	if (val.intval != (mci->pd_owned ? mci->pd_owned : J10_USB_UA)) {
		mci->pd_owned = 0;
		mci->pd_external = true;
		return 0;
	}
	if (mci->pd_external)
		return 0;
	target = rounddown(target, 100000);
	if (target == val.intval)
		return 0;
	val.intval = target;
	ret = mt6360_charger_set_ichg(mci, &val);
	if (ret)
		return ret;
	mci->pd_owned = target;
	ret = mt6360_charger_get_ichg(mci, &val);
	if (ret || val.intval != target)
		return ret ?: -EIO;
	if (target == J10_USB_UA)
		mci->pd_owned = 0;
	return 0;
}

static int j10_drop_limits(struct mt6360_chg_info *mci)
{
	int ret = mt6360_j10_apply(mci, J10_USB_UA);
	int ichg = j10_pd_ichg(mci, J10_USB_UA);

	mci->candidate = POWER_SUPPLY_USB_TYPE_UNKNOWN;
	mci->contract_ua = 0;
	return ret ?: ichg;
}

static int mt6360_charger_set_property(struct power_supply *psy,
				       enum power_supply_property psp,
				       const union power_supply_propval *val)
{
	struct mt6360_chg_info *mci = power_supply_get_drvdata(psy);
	int ret;

	/* linear_range_get_selector_within() takes unsigned input. */
	if (!mci || val->intval < 0)
		return -EINVAL;

	mutex_lock(&mci->chgdet_lock);
	if (mci->suspended) {
		ret = -EBUSY;
		goto out;
	}

	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		if (mci->j10) {
			ret = j10_drop_limits(mci);
			if (ret && val->intval)
				break;
		}
		ret = mt6360_charger_set_online(mci, val);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
		if (mci->j10 && val->intval > J10_ICHG_MAX_UA) {
			ret = -ERANGE;
			break;
		}
		ret = mt6360_charger_set_ichg(mci, val);
		if (!ret && mci->fixed_pd) {
			mci->pd_owned = 0;
			mci->pd_external = true;
		}
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
		if (mci->j10 && val->intval > J10_CV_UV) {
			ret = -ERANGE;
			break;
		}
		ret = mt6360_charger_set_cv(mci, val);
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		if (!mci->j10) {
			ret = mt6360_charger_set_aicr(mci, val);
			break;
		}
		/* The hardware cannot represent a ceiling below 100 mA.
		 * Use ONLINE=0 for force sleep.
		 */
		if (val->intval < MT6360_AICR_MIN) {
			ret = -ERANGE;
			break;
		}
		/* A writer may lower AICR immediately. Only a fresh, validated
		 * sample may increase it, including after the cap is lifted.
		 */
		mci->user_limit_ua = min(val->intval, J10_AC_UA);
		ret = mt6360_j10_apply(mci, mci->applied_ua);
		if (mci->pd_owned && mci->user_limit_ua < mci->pd_owned) {
			int lower = j10_pd_ichg(mci, mci->user_limit_ua <= J10_USB_UA ?
						J10_USB_UA : mci->user_limit_ua);

			if (!ret)
				ret = lower;
		}
		/* Re-sample on a relaxed limit instead of waiting for the
		 * next two-second poll. All detector checks still apply.
		 */
		if (!ret && mci->pwr_rdy && mci->applied_ua < mci->user_limit_ua)
			mod_delayed_work(system_wq, &mci->chrdet_work, 0);
		break;
	case POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT:
		ret = mt6360_charger_set_mivr(mci, val);
		break;
	case POWER_SUPPLY_PROP_PRECHARGE_CURRENT:
		ret = mt6360_charger_set_iprechg(mci, val);
		break;
	case POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT:
		ret = mt6360_charger_set_ieoc(mci, val);
		break;
	default:
		ret = -EINVAL;
	}
	if (!ret && mci->j10 && psp == POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT)
		power_supply_changed(psy);
out:
	mutex_unlock(&mci->chgdet_lock);
	return ret;
}

static int mt6360_charger_property_is_writeable(struct power_supply *psy,
					       enum power_supply_property psp)
{
	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
	case POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT:
	case POWER_SUPPLY_PROP_PRECHARGE_CURRENT:
	case POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT:
		return 1;
	default:
		return 0;
	}
}

static enum power_supply_property mt6360_charger_properties[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_MAX,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT,
	POWER_SUPPLY_PROP_PRECHARGE_CURRENT,
	POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT,
	POWER_SUPPLY_PROP_USB_TYPE,
	/* Only the J10 descriptor includes these ADC channels. */
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
};

static const struct power_supply_desc mt6360_charger_desc = {
	.type			= POWER_SUPPLY_TYPE_USB,
	.properties		= mt6360_charger_properties,
	.num_properties		= ARRAY_SIZE(mt6360_charger_properties),
	.get_property		= mt6360_charger_get_property,
	.set_property		= mt6360_charger_set_property,
	.property_is_writeable	= mt6360_charger_property_is_writeable,
	.usb_types		= BIT(POWER_SUPPLY_USB_TYPE_UNKNOWN) |
					  BIT(POWER_SUPPLY_USB_TYPE_SDP) |
					  BIT(POWER_SUPPLY_USB_TYPE_DCP) |
					  BIT(POWER_SUPPLY_USB_TYPE_CDP),
};

static const struct regulator_ops mt6360_chg_otg_ops = {
	.list_voltage = regulator_list_voltage_linear,
	.enable = regulator_enable_regmap,
	.disable = regulator_disable_regmap,
	.is_enabled = regulator_is_enabled_regmap,
	.set_voltage_sel = regulator_set_voltage_sel_regmap,
	.get_voltage_sel = regulator_get_voltage_sel_regmap,
};

static const struct regulator_desc mt6360_otg_rdesc = {
	.of_match = "usb-otg-vbus",
	.name = "usb-otg-vbus",
	.ops = &mt6360_chg_otg_ops,
	.owner = THIS_MODULE,
	.type = REGULATOR_VOLTAGE,
	.min_uV = 4425000,
	.uV_step = 25000,
	.n_voltages = 57,
	.vsel_reg = MT6360_PMU_CHG_CTRL5,
	.vsel_mask = MT6360_VOBST_MASK,
	.enable_reg = MT6360_PMU_CHG_CTRL1,
	.enable_mask = MT6360_OPA_MODE_MASK,
};

static void mt6360_release_dpdm(struct work_struct *work)
{
	struct mt6360_chg_info *mci = container_of(to_delayed_work(work),
						 struct mt6360_chg_info, release_dpdm);

	mutex_lock(&mci->chgdet_lock);
	/* A timeout queued for the previous cable may race a new attach. */
	if (time_after_eq(jiffies, mci->dpdm_until))
		phy_set_mode_ext(mci->usb2, PHY_MODE_USB_DEVICE, 2);
	mutex_unlock(&mci->chgdet_lock);
}

static int mt6360_usb_type(struct mt6360_chg_info *mci)
{
	unsigned int status;

	if (regmap_read(mci->regmap, MT6360_PMU_USB_STATUS1, &status))
		return POWER_SUPPLY_USB_TYPE_UNKNOWN;

	switch ((status & MT6360_USB_STATUS_MASK) >> MT6360_USB_STATUS_SHFT) {
	case MT6360_CHG_TYPE_SDP:
	case MT6360_CHG_TYPE_SDPNSTD:
		return POWER_SUPPLY_USB_TYPE_SDP;
	case MT6360_CHG_TYPE_CDP:
		return POWER_SUPPLY_USB_TYPE_CDP;
	case MT6360_CHG_TYPE_DCP:
		return POWER_SUPPLY_USB_TYPE_DCP;
	default:
		return POWER_SUPPLY_USB_TYPE_UNKNOWN;
	}
}

/* J10 routes APSD to XMUSB350. Read its existing unbound client passively.
 * Do not claim D+/D-, reconfigure the chip, or send a QC request.
 */
static int mt6360_j10_xm_type(bool *pd_allowed)
{
	struct device_node *np;
	struct i2c_client *client;
	int status = -ENODEV;

	np = of_find_node_by_path(J10_XM350_PATH);
	if (!np)
		return POWER_SUPPLY_USB_TYPE_UNKNOWN;
	if (!of_device_is_available(np) || !of_device_is_compatible(np, "xm,xmusb350-charger"))
		goto out;
	client = of_find_i2c_device_by_node(np);
	if (!client)
		goto out;
	if (device_trylock(&client->dev)) {
		if (device_is_registered(&client->dev) && !client->dev.driver &&
		    client->dev.of_node == np && client->adapter->nr == 9 &&
		    client->addr == 0x35 &&
		    i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_READ_WORD_DATA))
			status = i2c_smbus_read_word_data(client, J10_XM350_STATUS);
		device_unlock(&client->dev);
	}
	put_device(&client->dev);
out:
	of_node_put(np);
	/* Accept an error-free dedicated port or QC35_PD for a TCPM
	 * contract. Reject host ports, QC negotiation and detector errors.
	 */
	*pd_allowed = status == 5 || status == 0x0c;
	/* Only exact, error-free QC35_SDP/CDP/DCP are eligible. */
	switch (status) {
	case 3:
		return POWER_SUPPLY_USB_TYPE_SDP;
	case 4:
		return POWER_SUPPLY_USB_TYPE_CDP;
	case 5:
		return POWER_SUPPLY_USB_TYPE_DCP;
	default:
		return POWER_SUPPLY_USB_TYPE_UNKNOWN;
	}
}

static bool mt6360_j10_battery_ok(bool pd)
{
	struct power_supply *bat = power_supply_get_by_name("battery");
	union power_supply_propval val = {};
	bool ok;

	if (!bat)
		return false;
	ok = !power_supply_get_property(bat, POWER_SUPPLY_PROP_PRESENT, &val) &&
		val.intval == 1 &&
		!power_supply_get_property(bat, POWER_SUPPLY_PROP_HEALTH, &val) &&
		val.intval == POWER_SUPPLY_HEALTH_GOOD &&
		!power_supply_get_property(bat, POWER_SUPPLY_PROP_TEMP, &val) &&
		val.intval >= 150 && val.intval < (pd ? 500 : 420);
	if (ok && pd)
		ok = !power_supply_get_property(bat, POWER_SUPPLY_PROP_VOLTAGE_NOW, &val) &&
			val.intval >= 3500000 && val.intval < 4200000;
	power_supply_put(bat);
	return ok;
}

static bool j10_pd_ok(struct mt6360_chg_info *mci, int ua)
{
	union power_supply_propval val;
	bool online;
	int uv, raw;
	unsigned int stat;

	if (!j10_pd_ovp(mci) || !mt6360_j10_battery_ok(true) ||
	    mt6360_charger_get_cv(mci, &val) || val.intval > J10_CV_UV ||
	    mt6360_charger_get_ichg(mci, &val) || val.intval > J10_ICHG_MAX_UA ||
	    iio_read_channel_raw(mci->junction, &raw) < 0 ||
	    raw < 0 || raw > 4095 || raw * 105 < 8000 || raw * 105 >= 14500 ||
	    iio_read_channel_processed(mci->vbus, &uv) || uv < 8250000 || uv > 9750000 ||
	    mt6360_j10_charge_enabled(mci) != 1 ||
	    regmap_read(mci->regmap, MT6360_PMU_CHG_STAT1, &stat) ||
	    (stat & (MT6360_MIVR_EVT_MASK | MT6360_CHG_TREG_MASK)) ||
	    regmap_read(mci->regmap, MT6360_PMU_CHG_STAT, &stat) ||
	    (stat & MT6360_CHG_STAT_MASK) != BIT(MT6360_CHG_STAT_SHFT))
		return false;
	/* TEMP_JC is raw * 1.05 - 80 degrees C. Sample both sources again
	 * after the sleeping ADC reads.
	 */
	return j10_pd_contract() == ua &&
		!mt6360_get_chrdet_ext_stat(mci, &online) && online;
}

/* Caller holds chgdet_lock. Never borrow a 5 V ramp or a previous PDO. */
static int j10_pd_step(struct mt6360_chg_info *mci, int ua, int *type)
{
	union power_supply_propval val;
	int limit, next, ret;

	*type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
	if (ua <= J10_USB_UA || mci->user_limit_ua <= J10_USB_UA ||
	    time_before(jiffies, mci->cool_until))
		return j10_drop_limits(mci);
	if (!j10_pd_ok(mci, ua)) {
		if (mci->applied_ua > J10_USB_UA)
			mci->cool_until = jiffies + 30 * HZ;
		return j10_drop_limits(mci);
	}
	*type = POWER_SUPPLY_USB_TYPE_PD;
	if (mci->candidate != *type || mci->contract_ua != ua) {
		ret = j10_drop_limits(mci);
		if (ret)
			return ret;
		mci->contract_ua = ua;
		mci->candidate = *type;
		mci->raise_after = jiffies + msecs_to_jiffies(1200);
		return 0;
	}
	limit = min(mci->user_limit_ua, ua);
	next = min(mci->applied_ua, limit);
	if (!time_before(jiffies, mci->raise_after)) {
		next = min(next + 200000, limit);
		mci->raise_after = jiffies + HZ;
	}
	ret = mt6360_j10_apply(mci, next);
	if (ret)
		return ret;
	if (mt6360_charger_get_aicr(mci, &val) || val.intval != mci->applied_ua ||
	    !j10_pd_ovp(mci) || j10_pd_contract() != ua)
		return -EIO;
	return j10_pd_ichg(mci, mci->applied_ua);
}

static bool mt6360_j10_input_ok(struct mt6360_chg_info *mci, int type)
{
	union power_supply_propval val;
	unsigned int stat;
	bool online;
	int uv;

	if (!mci->vbus || !mt6360_j10_battery_ok(false) ||
	    mt6360_charger_get_cv(mci, &val) || val.intval > J10_CV_UV ||
	    mt6360_charger_get_ichg(mci, &val) || val.intval > J10_ICHG_MAX_UA)
		return false;
	/* MT6360 VBUSDIV5 scale is 6250 uV per count. */
	if (iio_read_channel_processed(mci->vbus, &uv) || uv < 4750000 || uv > 5250000)
		return false;
	if (mt6360_j10_charge_enabled(mci) != 1 ||
	    regmap_read(mci->regmap, MT6360_PMU_CHG_STAT1, &stat) ||
	    (stat & (MT6360_MIVR_EVT_MASK | MT6360_CHG_TREG_MASK)) ||
	    regmap_read(mci->regmap, MT6360_PMU_CHG_STAT, &stat) ||
	    (stat & MT6360_CHG_STAT_MASK) != BIT(MT6360_CHG_STAT_SHFT))
		return false;

	/* The ADC conversion sleeps. Re-check VBUS and type before raising. */
	return mt6360_usb_type(mci) == type &&
		!mt6360_get_chrdet_ext_stat(mci, &online) && online;
}

static int mt6360_j10_target(struct mt6360_chg_info *mci, int type)
{
	if ((type != POWER_SUPPLY_USB_TYPE_DCP && type != POWER_SUPPLY_USB_TYPE_CDP) ||
	    mci->user_limit_ua <= J10_USB_UA || time_before(jiffies, mci->cool_until))
		goto fallback;
	if (!mt6360_j10_input_ok(mci, type)) {
		/* Do not cycle rapidly on a weak cable or thermal boundary. */
		if (mci->applied_ua > J10_USB_UA)
			mci->cool_until = jiffies + 30 * HZ;
		goto fallback;
	}

	/* Require two stable samples, then ramp 500 -> 1000 -> 1500 mA. */
	if (mci->candidate != type) {
		mci->candidate = type;
		mci->raise_after = jiffies + 2 * HZ;
		return J10_USB_UA;
	}
	if (time_before(jiffies, mci->raise_after))
		return mci->applied_ua;
	mci->raise_after = jiffies + 2 * HZ;
	return min(mci->applied_ua + J10_USB_UA, J10_AC_UA);
fallback:
	mci->candidate = POWER_SUPPLY_USB_TYPE_UNKNOWN;
	return J10_USB_UA;
}

static void mt6360_set_dpdm(struct mt6360_chg_info *mci, bool enable)
{
	int ret;

	if (!mci->usb2)
		return;
	cancel_delayed_work(&mci->release_dpdm);
	ret = phy_set_mode_ext(mci->usb2, PHY_MODE_USB_DEVICE, enable ? 1 : 2);
	if (!ret && enable) {
		mci->dpdm_until = jiffies + msecs_to_jiffies(1500);
		mod_delayed_work(system_wq, &mci->release_dpdm, msecs_to_jiffies(1500));
	}
}

/* Threaded IRQs handle cable changes and drop the old limit immediately.
 * Slow ADC and battery reads, and all increases, are confined to work.
 */
static void mt6360_detect(struct mt6360_chg_info *mci, bool poll)
{
	int type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
	bool online, notify = false, retry = false;
	int previous, ret, xm, pd_ua = -ENODATA;
	bool pd_allowed = false;
	unsigned long delay = 0;

	mutex_lock(&mci->chgdet_lock);
	if (mci->suspended)
		goto out;
	if (!poll)
		mci->retries = 0;
	ret = mt6360_get_chrdet_ext_stat(mci, &online);
	if (ret) {
		retry = true;
		goto apply;
	}
	if (mci->pwr_rdy != online) {
		mci->pwr_rdy = online;
		mci->cool_until = jiffies;
		mci->retries = 0;
		notify = true;
		mt6360_set_dpdm(mci, online);
	}
	/* A failed write must be retried even without another VBUS edge. */
	if (mci->bc12_en != online || mci->bc12_error) {
		ret = regmap_update_bits(mci->regmap, MT6360_PMU_DEVICE_TYPE,
					 MT6360_USBCHGEN_MASK, online ? MT6360_USBCHGEN_MASK : 0);
		mci->bc12_error = !!ret;
		if (!ret)
			mci->bc12_en = online;
		retry = ret || online;
		goto apply;
	}
	if (!online)
		goto apply;

	type = mt6360_usb_type(mci);
	if (type != POWER_SUPPLY_USB_TYPE_UNKNOWN)
		mt6360_set_dpdm(mci, false);
	if (mci->j10) {
		xm = poll ? mt6360_j10_xm_type(&pd_allowed) : POWER_SUPPLY_USB_TYPE_UNKNOWN;
		if (mci->fixed_pd) {
			pd_ua = j10_pd_contract();
			/* A negotiated PD contract is authoritative over
			 * D+/D- typing. In PD mode XMUSB350 reports OCP or
			 * unknown and BC1.2 can report SDP once VBUS is at
			 * 9 V, as the stock 4.14 PD_ACTIVE override does.
			 */
			if (pd_ua > 0)
				pd_allowed = true;
			else if (poll && (type == POWER_SUPPLY_USB_TYPE_SDP ||
					  type == POWER_SUPPLY_USB_TYPE_CDP))
				pd_allowed = false;
		}
		/* Either detector may veto a higher limit. */
		if (xm == POWER_SUPPLY_USB_TYPE_SDP)
			type = POWER_SUPPLY_USB_TYPE_SDP;
		else if (type != POWER_SUPPLY_USB_TYPE_SDP && type != xm)
			type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
	}
	retry = type == POWER_SUPPLY_USB_TYPE_UNKNOWN;
apply:
	if (mci->j10) {
		previous = mci->applied_ua;
		if (mci->fixed_pd && (pd_ua || mci->contract_ua || mci->pd_owned)) {
			if (pd_ua > 0 && pd_allowed) {
				/* IRQs only report VBUS edges. With a live
				 * contract keep the last validated type and
				 * limits; the poll revalidates and ramps.
				 */
				if (poll)
					ret = j10_pd_step(mci, pd_ua, &type);
				else
					type = READ_ONCE(mci->psy_usb_type);
			} else {
				ret = j10_drop_limits(mci);
			}
			if (!ret && type == POWER_SUPPLY_USB_TYPE_PD)
				retry = false;
		} else {
			ret = mt6360_j10_apply(mci, mt6360_j10_target(mci,
						poll ? type : POWER_SUPPLY_USB_TYPE_UNKNOWN));
		}
		if (ret) {
			dev_warn_ratelimited(mci->dev, "limit update failed: %d\n", ret);
			if (type == POWER_SUPPLY_USB_TYPE_PD)
				type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
			ret = j10_drop_limits(mci);
			retry = true;
		}
		notify |= previous != mci->applied_ua;
		if (mci->pwr_rdy || ret)
			delay = poll ? (mci->contract_ua ? HZ : 2 * HZ) : msecs_to_jiffies(350);
	}

	/* Charge termination and faults do not cause a VBUS or BC1.2
	 * transition. Report changes from the existing poll, once each.
	 */
	if (mci->j10 && poll && mci->pwr_rdy) {
		union power_supply_propval status;

		if (!mt6360_charger_get_status(mci, &status) &&
		    mci->last_status != status.intval) {
			mci->last_status = status.intval;
			notify = true;
		}
	}
	if (mci->psy_usb_type != type) {
		WRITE_ONCE(mci->psy_usb_type, type);
		notify = true;
	}
	if (notify)
		power_supply_changed(mci->psy);

	if (retry && mci->retries < 5) {
		mci->retries++;
		delay = msecs_to_jiffies(350);
	}
	if (delay)
		mod_delayed_work(system_wq, &mci->chrdet_work, delay);
out:
	mutex_unlock(&mci->chgdet_lock);
}

static void mt6360_chrdet_work(struct work_struct *work)
{
	struct mt6360_chg_info *mci = container_of(to_delayed_work(work),
						 struct mt6360_chg_info, chrdet_work);

	mt6360_detect(mci, true);
}

static irqreturn_t mt6360_charger_irq(int irq, void *data)
{
	mt6360_detect(data, false);
	return IRQ_HANDLED;
}

static int mt6360_chg_irq_register(struct platform_device *pdev)
{
	const struct {
		const char *name;
		irq_handler_t handler;
	} irq_descs[] = {
		{ "attach_i", mt6360_charger_irq },
		{ "chrdet_ext_evt", mt6360_charger_irq }
	};
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(irq_descs); i++) {
		ret = platform_get_irq_byname(pdev, irq_descs[i].name);
		if (ret < 0)
			return ret;

		ret = devm_request_threaded_irq(&pdev->dev, ret, NULL,
						irq_descs[i].handler,
						IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
						irq_descs[i].name,
						platform_get_drvdata(pdev));
		if (ret < 0)
			return dev_err_probe(&pdev->dev, ret, "Failed to request %s irq\n",
					     irq_descs[i].name);
	}

	return 0;
}

static u32 mt6360_vinovp_trans_to_sel(u32 val)
{
	u32 vinovp_tbl[] = { 5500000, 6500000, 11000000, 14500000 };
	int i;

	/* Select the smaller and equal supported value */
	for (i = 0; i < ARRAY_SIZE(vinovp_tbl)-1; i++) {
		if (val < vinovp_tbl[i+1])
			break;
	}
	return i;
}

static int mt6360_chg_init_setting(struct mt6360_chg_info *mci)
{
	int ret;
	u32 sel;

	sel = mt6360_vinovp_trans_to_sel(mci->vinovp);
	ret = regmap_update_bits(mci->regmap, MT6360_PMU_CHG_CTRL19,
				  MT6360_VINOVP_MASK, sel << MT6360_VINOVP_SHFT);
	if (ret)
		return dev_err_probe(mci->dev, ret, "%s: Failed to apply vinovp\n", __func__);
	ret = regmap_update_bits(mci->regmap, MT6360_PMU_DEVICE_TYPE,
				 MT6360_USBCHGEN_MASK, 0);
	if (ret)
		return dev_err_probe(mci->dev, ret, "%s: Failed to disable bc12\n", __func__);
	if (mci->j10) {
		/* Clamp stale bootloader limits before switching to AICR. */
		mci->applied_ua = J10_USB_UA;
		mci->user_limit_ua = J10_AC_UA;
		ret = mt6360_j10_apply(mci, J10_USB_UA);
		if (ret)
			return dev_err_probe(mci->dev, ret, "Failed to set safe AICR\n");
	}
	ret = regmap_update_bits(mci->regmap, MT6360_PMU_CHG_CTRL2,
				 MT6360_IINLMTSEL_MASK,
				 MT6360_IINLMTSEL_AICR <<
					MT6360_IINLMTSEL_SHFT);
	if (ret)
		return dev_err_probe(mci->dev, ret,
				     "%s: Failed to switch iinlmtsel to aicr\n", __func__);
	usleep_range(5000, 6000);
	ret = regmap_update_bits(mci->regmap, MT6360_PMU_CHG_CTRL3,
				 MT6360_ILIM_EN_MASK, 0);
	if (ret)
		return dev_err_probe(mci->dev, ret,
				     "%s: Failed to disable ilim\n", __func__);
	ret = regmap_update_bits(mci->regmap, MT6360_PMU_CHG_CTRL10,
				 MT6360_OTG_OC_MASK, MT6360_OTG_OC_MASK);
	if (ret)
		return dev_err_probe(mci->dev, ret,
				     "%s: Failed to config otg oc to 3A\n", __func__);
	return 0;
}

static int mt6360_charger_suspend(struct device *dev)
{
	struct mt6360_chg_info *mci = dev_get_drvdata(dev);
	int ret;

	if (!mci->j10)
		return 0;

	/* No temperature or cable polling until the bus is resumed. */
	mutex_lock(&mci->chgdet_lock);
	ret = j10_drop_limits(mci);
	if (!ret)
		WRITE_ONCE(mci->suspended, true);
	mutex_unlock(&mci->chgdet_lock);
	if (ret)
		return ret;
	cancel_delayed_work_sync(&mci->chrdet_work);
	return 0;
}

static int mt6360_charger_resume(struct device *dev)
{
	struct mt6360_chg_info *mci = dev_get_drvdata(dev);

	if (mci->j10) {
		mutex_lock(&mci->chgdet_lock);
		WRITE_ONCE(mci->suspended, false);
		mci->retries = 0;
		mod_delayed_work(system_wq, &mci->chrdet_work, 0);
		mutex_unlock(&mci->chgdet_lock);
	}
	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(mt6360_charger_pm_ops, mt6360_charger_suspend,
				mt6360_charger_resume);

static void mt6360_charger_shutdown(struct platform_device *pdev)
{
	if (mt6360_charger_suspend(&pdev->dev))
		dev_warn(&pdev->dev, "Failed to restore safe AICR\n");
}

static int j10_pd_event(struct notifier_block *nb, unsigned long event, void *data)
{
	struct mt6360_chg_info *mci = container_of(nb, struct mt6360_chg_info, pd_nb);
	struct power_supply *psy = data;

	if (event == PSY_EVENT_PROP_CHANGED && !READ_ONCE(mci->suspended) &&
	    !strcmp(psy->desc->name, "tcpm-source-psy-5-004e"))
		mod_delayed_work(system_wq, &mci->chrdet_work, 0);
	return NOTIFY_OK;
}

static void j10_pd_unregister(void *data)
{
	struct mt6360_chg_info *mci = data;

	power_supply_unreg_notifier(&mci->pd_nb);
}

static int mt6360_charger_probe(struct platform_device *pdev)
{
	struct mt6360_chg_info *mci;
	struct power_supply_config charger_cfg = {};
	struct regulator_config config = { };
	int ret;

	mci = devm_kzalloc(&pdev->dev, sizeof(*mci), GFP_KERNEL);
	if (!mci)
		return -ENOMEM;

	mci->dev = &pdev->dev;
	mci->vinovp = 6500000;
	mutex_init(&mci->chgdet_lock);
	platform_set_drvdata(pdev, mci);

	ret = device_property_read_u32(&pdev->dev, "richtek,vinovp-microvolt", &mci->vinovp);
	if (ret)
		dev_warn(&pdev->dev, "Failed to parse vinovp in DT, keep default 6.5v\n");

	mci->regmap = dev_get_regmap(pdev->dev.parent, NULL);
	if (!mci->regmap)
		return dev_err_probe(&pdev->dev, -ENODEV, "Failed to get parent regmap\n");

	if (of_machine_is_compatible("xiaomi,cannon")) {
		struct device_node *np = of_find_node_by_path("/mtu3_0@11200000");

		if (np) {
			mci->usb2 = devm_of_phy_get(mci->dev, np, "port0_phy");
			of_node_put(np);
			if (IS_ERR(mci->usb2))
				return dev_err_probe(mci->dev, PTR_ERR(mci->usb2),
						     "USB2 PHY unavailable\n");
			ret = devm_delayed_work_autocancel(mci->dev,
						&mci->release_dpdm, mt6360_release_dpdm);
			if (ret)
				return ret;
		}
	}

	mci->j10 = of_machine_is_compatible("xiaomi,cezanne");
	if (mci->j10) {
		if (device_property_read_bool(mci->dev, "xiaomi,j10-fixed-pd") &&
		    mci->vinovp == 11000000) {
			mci->junction = devm_iio_channel_get(mci->dev, "temp-jc");
			if (IS_ERR(mci->junction))
				return dev_err_probe(mci->dev, PTR_ERR(mci->junction),
						     "PD needs junction ADC\n");
			mci->fixed_pd = true;
		} else {
			mci->vinovp = min(mci->vinovp, 6500000U);
		}
		mci->vbus = devm_iio_channel_get(mci->dev, "vbus");
		if (IS_ERR(mci->vbus)) {
			if (PTR_ERR(mci->vbus) == -EPROBE_DEFER)
				return -EPROBE_DEFER;
			dev_warn(mci->dev, "VBUS ADC unavailable, keeping USB limit\n");
			mci->vbus = NULL;
		}
		mci->ibus = devm_iio_channel_get(mci->dev, "ibus");
		if (IS_ERR(mci->ibus)) {
			if (PTR_ERR(mci->ibus) == -EPROBE_DEFER)
				return -EPROBE_DEFER;
			mci->ibus = NULL;
		}
	}

	ret = mt6360_chg_init_setting(mci);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "Failed to initial setting\n");

	memcpy(&mci->psy_desc, &mt6360_charger_desc, sizeof(mci->psy_desc));
	if (!mci->j10)
		mci->psy_desc.num_properties -= 2;
	if (mci->fixed_pd)
		mci->psy_desc.usb_types |= BIT(POWER_SUPPLY_USB_TYPE_PD);
	mci->psy_desc.name = dev_name(&pdev->dev);
	charger_cfg.drv_data = mci;
	charger_cfg.fwnode = dev_fwnode(&pdev->dev);
	mci->psy = devm_power_supply_register(&pdev->dev,
					      &mci->psy_desc, &charger_cfg);
	if (IS_ERR(mci->psy))
		return dev_err_probe(&pdev->dev, PTR_ERR(mci->psy),
				     "Failed to register power supply dev\n");

	/* Finish work before unregistering the power supply on probe failure. */
	ret = devm_delayed_work_autocancel(mci->dev, &mci->chrdet_work, mt6360_chrdet_work);
	if (ret)
		return ret;

	ret = mt6360_chg_irq_register(pdev);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "Failed to register irqs\n");

	config.dev = &pdev->dev;
	config.regmap = mci->regmap;
	mci->otg_rdev = devm_regulator_register(&pdev->dev, &mt6360_otg_rdesc,
						&config);
	if (IS_ERR(mci->otg_rdev))
		return PTR_ERR(mci->otg_rdev);

	if (mci->fixed_pd) {
		mci->pd_nb.notifier_call = j10_pd_event;
		ret = power_supply_reg_notifier(&mci->pd_nb);
		if (ret)
			return ret;
		ret = devm_add_action_or_reset(mci->dev, j10_pd_unregister, mci);
		if (ret)
			return ret;
	}
	schedule_delayed_work(&mci->chrdet_work, 0);

	return 0;
}

/* The J10 TCPCI driver checks the actual PMU before advertising its 9 V sink PDO. */
int j10_mt6360_pd_ready(void);
int j10_mt6360_pd_ready(void)
{
	struct power_supply *chg = power_supply_get_by_name("mt6360-chg.1.auto");
	struct mt6360_chg_info *mci;
	int ret = -ENODEV;

	if (!chg)
		return -EPROBE_DEFER;
	if (chg->desc->get_property == mt6360_charger_get_property) {
		mci = power_supply_get_drvdata(chg);
		mutex_lock(&mci->chgdet_lock);
		if (!mci->suspended && j10_pd_ovp(mci))
			ret = 0;
		mutex_unlock(&mci->chgdet_lock);
	}
	power_supply_put(chg);
	return ret;
}
EXPORT_SYMBOL_GPL(j10_mt6360_pd_ready);

static const struct of_device_id __maybe_unused mt6360_charger_of_id[] = {
	{ .compatible = "mediatek,mt6360-chg", },
	{},
};
MODULE_DEVICE_TABLE(of, mt6360_charger_of_id);

static const struct platform_device_id mt6360_charger_id[] = {
	{ "mt6360-chg", 0 },
	{},
};
MODULE_DEVICE_TABLE(platform, mt6360_charger_id);

static struct platform_driver mt6360_charger_driver = {
	.driver = {
		.name = "mt6360-chg",
		.of_match_table = of_match_ptr(mt6360_charger_of_id),
		.pm = pm_sleep_ptr(&mt6360_charger_pm_ops),
	},
	.probe = mt6360_charger_probe,
	.remove = mt6360_charger_shutdown,
	.shutdown = mt6360_charger_shutdown,
	.id_table = mt6360_charger_id,
};
module_platform_driver(mt6360_charger_driver);

MODULE_AUTHOR("Gene Chen <gene_chen@richtek.com>");
MODULE_DESCRIPTION("MT6360 Charger Driver");
MODULE_LICENSE("GPL");
