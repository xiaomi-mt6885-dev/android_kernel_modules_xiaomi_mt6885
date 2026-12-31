// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 AP AUXADC. J10's modem RPC expects a calibrated 12-bit code. */
#include <linux/delay.h>
#include <linux/iio/iio.h>
#include <linux/iopoll.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/unaligned.h>

#define INFRA_SET	0x88
#define INFRA_CLR	0x8c
#define INFRA_STA	0x94
#define AUXADC_GATE	BIT(10)
#define ADC_SET		0x08
#define ADC_CLR		0x0c
#define ADC_DATA(n)	(0x14 + (n) * 4)
#define ADC_READY	BIT(12)
#define ADC_MISC	0x94
#define ADC_POWER	BIT(14)

struct j10_adc {
	struct mutex lock;
	struct regmap *infra;
	void __iomem *base;
	bool restore_gate, restore_power;
	int gain, offset;
};

static int j10_calibration(struct j10_adc *adc, const u8 *data, int len, u32 index)
{
	u32 count, trim;

	/* LK devinfo_tag is little endian even though DT cells are big endian. */
	if (!data || len < 4)
		return -ENODATA;
	count = get_unaligned_le32(data);
	if (count > (len - 4) / 4 || index >= count)
		return -EINVAL;
	trim = get_unaligned_le32(data + 4 + index * 4);
	if (trim == U32_MAX)
		return -ENODATA;
	if (trim & BIT(20)) {
		adc->offset = (int)(trim & 0x3ff) - 512;
		adc->gain = (int)((trim >> 10) & 0x3ff) - 512;
	}
	return 0;
}

static int j10_correct(struct j10_adc *adc, int raw)
{
	int code = 4096 * (raw - adc->offset) / (4096 + adc->gain);

	return clamp(code, 0, 4095);
}

static int j10_read(struct iio_dev *indio, const struct iio_chan_spec *chan,
		    int *val, int *val2, long mask)
{
	struct j10_adc *adc = iio_priv(indio);
	void __iomem *data = adc->base + ADC_DATA(chan->channel);
	u32 sample, bit = BIT(chan->channel);
	int ret;

	if (mask != IIO_CHAN_INFO_RAW && mask != IIO_CHAN_INFO_PROCESSED)
		return -EINVAL;
	mutex_lock(&adc->lock);
	writel(bit, adc->base + ADC_CLR);
	ret = readl_poll_timeout(data, sample, !(sample & ADC_READY), 1000, 10000);
	if (!ret) {
		writel(bit, adc->base + ADC_SET);
		udelay(25);
		/* MT6768-compatible hardware shares the global busy bit with MD. */
		ret = readl_poll_timeout(data, sample, sample & ADC_READY, 1000, 10000);
		writel(bit, adc->base + ADC_CLR);
	}
	mutex_unlock(&adc->lock);
	if (ret)
		return ret;
	*val = j10_correct(adc, sample & 0xfff);
	if (mask == IIO_CHAN_INFO_PROCESSED)
		*val = *val * 1500 / 4096;
	return IIO_VAL_INT;
}

#define ADC_CH(n) { .type = IIO_VOLTAGE, .indexed = 1, .channel = (n), \
		    .info_mask_separate = BIT(IIO_CHAN_INFO_RAW) | \
					  BIT(IIO_CHAN_INFO_PROCESSED) }
static const struct iio_chan_spec j10_channels[] = {
	ADC_CH(0), ADC_CH(1), ADC_CH(2), ADC_CH(3), ADC_CH(4),
};
static const struct iio_info j10_info = { .read_raw = j10_read };

static void j10_adc_restore(void *priv)
{
	struct j10_adc *adc = priv;

	if (adc->restore_power)
		writel(readl(adc->base + ADC_MISC) & ~ADC_POWER, adc->base + ADC_MISC);
	if (adc->restore_gate)
		regmap_write(adc->infra, INFRA_SET, AUXADC_GATE);
}

static int j10_adc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct of_phandle_args clock;
	struct resource *mem = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	struct iio_dev *indio;
	struct j10_adc *adc;
	const u8 *tag;
	u32 v, idx;
	int len, ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") || !mem ||
	    mem->start != 0x11001000 || resource_size(mem) < 0x98)
		return -ENODEV;
	if (of_property_read_u32(np, "mediatek,cali-en-bit", &v) || v != 20 ||
	    of_property_read_u32(np, "mediatek,cali-ge-bit", &v) || v != 10 ||
	    of_property_read_u32(np, "mediatek,cali-oe-bit", &v) || v ||
	    of_property_read_u32(np, "mediatek,cali-efuse-index", &idx) || idx != 113)
		return -EINVAL;

	indio = devm_iio_device_alloc(dev, sizeof(*adc));
	if (!indio)
		return -ENOMEM;
	adc = iio_priv(indio);
	mutex_init(&adc->lock);
	np = of_find_node_by_path("/chosen");
	if (!np)
		return -ENODEV;
	tag = of_get_property(np, "atag,devinfo", &len);
	ret = j10_calibration(adc, tag, tag ? len : 0, idx);
	of_node_put(np);
	if (ret)
		return dev_err_probe(dev, ret, "invalid LK AUXADC calibration\n");

	/* Gate 37 is AP-owned. Do not switch the independent modem gate 41. */
	ret = of_parse_phandle_with_args(dev->of_node, "clocks", "#clock-cells", 0, &clock);
	if (ret)
		return ret;
	if (clock.args_count != 1 || clock.args[0] != 37 ||
	    !of_device_is_compatible(clock.np, "mediatek,infracfg_ao")) {
		of_node_put(clock.np);
		return -EINVAL;
	}
	adc->infra = syscon_node_to_regmap(clock.np);
	of_node_put(clock.np);
	if (IS_ERR(adc->infra))
		return PTR_ERR(adc->infra);
	adc->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(adc->base))
		return PTR_ERR(adc->base);
	ret = regmap_read(adc->infra, INFRA_STA, &v);
	if (ret)
		return ret;
	adc->restore_gate = !!(v & AUXADC_GATE);
	ret = devm_add_action_or_reset(dev, j10_adc_restore, adc);
	if (ret)
		return ret;
	if (adc->restore_gate) {
		ret = regmap_write(adc->infra, INFRA_CLR, AUXADC_GATE);
		if (ret)
			return ret;
		ret = regmap_read_poll_timeout(adc->infra, INFRA_STA, v,
					       !(v & AUXADC_GATE), 5, 1000);
		if (ret)
			return ret;
	}
	v = readl(adc->base + ADC_MISC);
	if (!(v & ADC_POWER)) {
		adc->restore_power = true;
		writel(v | ADC_POWER, adc->base + ADC_MISC);
		usleep_range(1000, 1500);
	}
	indio->name = "j10-auxadc";
	indio->info = &j10_info;
	indio->modes = INDIO_DIRECT_MODE;
	indio->channels = j10_channels;
	indio->num_channels = ARRAY_SIZE(j10_channels);
	return devm_iio_device_register(dev, indio);
}

static const struct of_device_id j10_adc_match[] = {
	{ .compatible = "mediatek,mt6768-auxadc" }, {}
};
MODULE_DEVICE_TABLE(of, j10_adc_match);
static struct platform_driver j10_adc_driver = {
	.probe = j10_adc_probe,
	.driver = { .name = "j10-auxadc", .of_match_table = j10_adc_match },
};
module_platform_driver(j10_adc_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("MT6885 Cezanne AP AUXADC");
