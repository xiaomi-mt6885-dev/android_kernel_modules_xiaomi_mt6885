/* SPDX-License-Identifier: GPL-2.0-only */
/* Included after struct j10_fsa. Use its existing input, never a second jack. */
#include <linux/iio/consumer.h>
#include <linux/nvmem-consumer.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>

#define J10_CON1	0x268a
#define J10_CON25	0x26ba
#define J10_BIAS1	0x2528
#define J10_ADC5	0x1092

static int j10_read_ab(struct j10_fsa *fsa)
{
	struct regmap *map = fsa->pmic;
	unsigned int con1, bias, ab;

	if (regmap_read(map, J10_CON1, &con1) || !(con1 & 1) ||
	    regmap_read(map, J10_BIAS1, &bias) || !j10_powered(con1, bias) ||
	    regmap_read(map, J10_CON25, &ab))
		return -ENODATA;
	return (ab >> 6) & 3;
}

static int j10_read_button(struct j10_fsa *fsa)
{
	unsigned int adc5;
	int mv;

	if (!fsa->adc || iio_read_channel_processed(fsa->adc, &mv) < 0 ||
	    regmap_read(fsa->pmic, J10_ADC5, &adc5) || !j10_valid_adc(mv, adc5))
		return 0;
	return j10_button(mv, fsa->offset, fsa->limits);
}

/* Called under fsa->lock. Release the previous key before unplugging. */
static void j10_report(struct j10_fsa *fsa, bool routed, int ab, int key)
{
	struct j10_sample *s = &fsa->sample;
	enum j10_jack old_jack = s->jack;
	int old_key = s->key;

	j10_step(s, routed, ab, key);
	if (old_jack == s->jack && old_key == s->key)
		return;
	if (old_key && old_key != s->key)
		input_report_key(fsa->input, old_key, 0);
	if (old_jack != s->jack) {
		input_report_switch(fsa->input, SW_HEADPHONE_INSERT,
				    s->jack == J10_HEADPHONE);
		input_report_switch(fsa->input, SW_MICROPHONE_INSERT,
				    s->jack == J10_HEADSET);
	}
	if (s->key && old_key != s->key)
		input_report_key(fsa->input, s->key, 1);
	input_sync(fsa->input);
}

static void j10_poll(struct work_struct *work)
{
	struct j10_fsa *fsa = container_of(to_delayed_work(work), struct j10_fsa, poll);
	unsigned int status, epoch, delay;
	bool sample_key;
	int ab, key = 0;

	mutex_lock(&fsa->lock);
	if (fsa->stopped || !fsa->routed || delayed_work_pending(&fsa->poll))
		goto out;
	epoch = fsa->epoch;
	sample_key = fsa->sample.armed || fsa->sample.press_pending;
	mutex_unlock(&fsa->lock);

	/* Never hold up detach while an AUXADC conversion is in flight. */
	ab = j10_read_ab(fsa);
	if (ab == 0 && sample_key) {
		key = j10_read_button(fsa);
		ab = j10_read_ab(fsa);
	}

	mutex_lock(&fsa->lock);
	if (epoch != fsa->epoch || fsa->stopped || !fsa->routed)
		goto out;
	if (regmap_read(fsa->map, FSA_STATUS, &status) || (status & 0xf) != 0xa) {
		j10_report(fsa, false, 0, 0);
		ab = -EIO;
	} else {
		j10_report(fsa, true, ab, key);
	}
	if (ab < 0 || ab == 2) {
		/* Bound unsuccessful attempts, including an unpowered detector. */
		if (++fsa->misses >= 25)
			goto out;
		delay = 200;
	} else {
		fsa->misses = 0;
		if (fsa->sample.press_pending || fsa->sample.mic_pending)
			delay = 12;
		else
			delay = fsa->sample.jack == J10_HEADSET ? 24 : 100;
	}
	mod_delayed_work(system_freezable_wq, &fsa->poll, msecs_to_jiffies(delay));
out:
	mutex_unlock(&fsa->lock);
}

static void report_output(struct j10_fsa *fsa, bool inserted)
{
	fsa->epoch++;
	fsa->routed = inserted;
	fsa->misses = 0;
	if (!inserted) {
		cancel_delayed_work(&fsa->poll);
		j10_report(fsa, false, 0, 0);
	} else if (fsa->pmic) {
		mod_delayed_work(system_freezable_wq, &fsa->poll, 0);
	} else {
		j10_report(fsa, true, -ENODEV, 0);
	}
}

/* No MFD private data, IRQ claim, register writes or bias control. */
static struct regmap *j10_get_pmic(struct device *dev)
{
	struct device_node *np;
	struct platform_device *pwrap;
	struct regmap *map = NULL;

	np = of_parse_phandle(dev->of_node, "xiaomi,accdet-pwrap", 0);
	if (!of_device_is_available(np) ||
	    !of_device_is_compatible(np, "mediatek,mt6885-pwrap")) {
		of_node_put(np);
		return NULL;
	}
	pwrap = of_find_device_by_node(np);
	of_node_put(np);
	if (!pwrap)
		return NULL;
	if (device_trylock(&pwrap->dev)) {
		if (device_is_bound(&pwrap->dev) &&
		    device_link_add(dev, &pwrap->dev, DL_FLAG_AUTOREMOVE_CONSUMER))
			map = dev_get_regmap(&pwrap->dev, NULL);
		device_unlock(&pwrap->dev);
	}
	put_device(&pwrap->dev);
	return map;
}

static void j10_accdet_init(struct j10_fsa *fsa)
{
	const char *prop = "headset-three-key-threshold";
	struct device_node *np = of_find_node_by_path("/accdet");
	struct nvmem_device *efuse;
	struct iio_channel *adc;
	unsigned int mode, vref;
	__le16 row;
	bool valid;

	INIT_DELAYED_WORK(&fsa->poll, j10_poll);
	valid = of_device_is_available(np) &&
		of_device_is_compatible(np, "mediatek,pmic-accdet") &&
		!of_property_read_u32(np, "accdet-mic-mode", &mode) && mode == 2 &&
		!of_property_read_u32(np, "accdet-mic-vol", &vref) && vref == 5 &&
		of_property_count_u32_elems(np, prop) == 4 &&
		!of_property_read_u32_array(np, prop, fsa->limits, 4) &&
		j10_thresholds(fsa->limits);
	of_node_put(np);
	if (!valid)
		return;
	fsa->pmic = j10_get_pmic(fsa->dev);
	if (!fsa->pmic)
		return;
	adc = devm_iio_channel_get(fsa->dev, "accdet");
	if (IS_ERR(adc))
		return;
	efuse = devm_nvmem_device_get(fsa->dev, "pmic-accdet");
	if (IS_ERR(efuse) ||
	    nvmem_device_read(efuse, 109 * 2, sizeof(row), &row) != sizeof(row))
		return;
	fsa->offset = j10_offset(le16_to_cpu(row));
	fsa->adc = adc;
	input_set_capability(fsa->input, EV_KEY, KEY_MEDIA);
	input_set_capability(fsa->input, EV_KEY, J10_PREVIOUS);
	input_set_capability(fsa->input, EV_KEY, J10_NEXT);
}
