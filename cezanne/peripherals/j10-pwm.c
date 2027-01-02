// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 J10, from the stock mt6885 PWM HAL and clk-mt6885 gate layout. */
#include <linux/delay.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include "j10-pwm.h"

#define IR	0
#define MOTOR	2
#define CH(n)	(0x10 + (n) * 0x40)
#define GATE_SET	0x80
#define GATE_CLR	0x84
#define GATE_STA	0x90
#define SOURCE		0x410
#define IDLE		(-1)

/* The block clock select is shared. Never switch sources under another user. */
struct j10_pwm {
	struct mutex lock;
	void __iomem *base;
	struct regmap *infra;
	u32 saved_src, saved_gates, mask;
	int owner;
	bool gone;
};

static int begin(struct j10_pwm *p, unsigned int n)
{
	u32 gates = BIT(15) | BIT(21) | BIT(16 + n);
	u32 val;
	int ret;

	if (p->gone)
		return -ENODEV;
	if (p->owner != IDLE)
		return -EBUSY;
	ret = regmap_read(p->infra, GATE_STA, &val);
	if (ret)
		return ret;
	p->saved_gates = val & gates;
	ret = regmap_read(p->infra, SOURCE, &p->saved_src);
	if (ret)
		return ret;
	ret = regmap_write(p->infra, GATE_CLR, p->saved_gates);
	if (ret)
		return ret;
	ret = regmap_read_poll_timeout(p->infra, GATE_STA, val, !(val & gates), 1, 1000);
	if (ret)
		goto restore;
	if (readl(p->base) & GENMASK(3, 0)) {
		ret = -EBUSY;
		goto restore;
	}
	p->mask = GENMASK(13, 12) | (3U << (2 * n));
	ret = regmap_update_bits(p->infra, SOURCE, p->mask, BIT(12) | BIT(2 * n));
	if (ret)
		goto restore;
	p->owner = n;
	return 0;
restore:
	regmap_write(p->infra, GATE_SET, p->saved_gates);
	return ret;
}

static int end(struct j10_pwm *p, unsigned int n)
{
	int ret, gates;

	if (p->owner != n)
		return 0;
	writel(readl(p->base) & ~BIT(n), p->base);
	readl(p->base);
	usleep_range(1000, 1200);
	ret = regmap_update_bits(p->infra, SOURCE, p->mask, p->saved_src);
	gates = regmap_write(p->infra, GATE_SET, p->saved_gates);
	p->owner = IDLE;
	return ret ?: gates;
}

static int request(struct pwm_chip *chip, struct pwm_device *pwm)
{
	return pwm->hwpwm == IR || pwm->hwpwm == MOTOR ? 0 : -ENODEV;
}

static void release(struct pwm_chip *chip, struct pwm_device *pwm)
{
	struct j10_pwm *p = pwmchip_get_drvdata(chip);

	mutex_lock(&p->lock);
	end(p, pwm->hwpwm);
	mutex_unlock(&p->lock);
}

/* Do not let generic PWM clients start a continuous motor or LED drive. */
static int apply(struct pwm_chip *chip, struct pwm_device *pwm,
		 const struct pwm_state *state)
{
	if (state->enabled)
		return -EOPNOTSUPP;
	release(chip, pwm);
	return 0;
}

static const struct pwm_ops ops = {
	.request = request,
	.free = release,
	.apply = apply,
};

int j10_pwm_burst(struct pwm_device *pwm, bool fast, unsigned int pulses)
{
	struct j10_pwm *p;
	void __iomem *r;
	int ret;

	if (!pwm || pwm->chip->ops != &ops || pwm->hwpwm != MOTOR)
		return -EINVAL;
	if (pulses > U16_MAX)
		return -ERANGE;
	p = pwmchip_get_drvdata(pwm->chip);
	mutex_lock(&p->lock);
	if (!pulses) {
		ret = end(p, MOTOR);
		goto done;
	}
	ret = begin(p, MOTOR);
	if (ret)
		goto done;
	r = p->base + CH(MOTOR);
	writel(BIT(15) | (fast ? 6 : BIT(3)), r);
	writel(0, r + 0x0c);
	writel(pulses, r + 0x28);
	writel(fast ? 21 : 9, r + 0x2c);
	writel(fast ? 10 : 4, r + 0x30);
	writel(readl(p->base) | BIT(MOTOR), p->base);
done:
	mutex_unlock(&p->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(j10_pwm_burst);

int j10_pwm_ir(struct pwm_device *pwm, dma_addr_t addr, u32 words,
	       u32 ticks, u32 duration_us)
{
	struct j10_pwm *p;
	void __iomem *r;
	int ret;

	if (!pwm || pwm->chip->ops != &ops || pwm->hwpwm != IR ||
	    upper_32_bits(addr) || !words || words > 65536 ||
	    !ticks || ticks > 65536 || !duration_us || duration_us > 1000000 ||
	    DIV_ROUND_UP_ULL((u64)words * 32 * ticks, 26) != duration_us)
		return -EINVAL;
	p = pwmchip_get_drvdata(pwm->chip);
	mutex_lock(&p->lock);
	ret = begin(p, IR);
	if (ret)
		goto done;
	r = p->base + CH(IR);
	writel(BIT(5) | (31 << 9), r);
	writel(ticks - 1, r + 4);
	writel(ticks - 1, r + 8);
	writel(0, r + 0xc);
	writel(lower_32_bits(addr), r + 0x10);
	writel(readl(r + 0x3c) & ~0xfU, r + 0x3c);
	writel(words - 1, r + 0x14);
	writel(1, r + 0x28);
	writel(readl(p->base) | BIT(IR), p->base);
	usleep_range(duration_us, duration_us + 200);
	ret = end(p, IR);
done:
	mutex_unlock(&p->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(j10_pwm_ir);

static int j10_pwm_probe(struct platform_device *pdev)
{
	struct pwm_chip *chip;
	struct j10_pwm *p;
	struct resource *res;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;
	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res || res->start != 0x11006000 || resource_size(res) != 0x1000)
		return -ENODEV;
	chip = devm_pwmchip_alloc(&pdev->dev, 4, sizeof(*p));
	if (IS_ERR(chip))
		return PTR_ERR(chip);
	p = pwmchip_get_drvdata(chip);
	p->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(p->base))
		return PTR_ERR(p->base);
	p->infra = syscon_regmap_lookup_by_compatible("mediatek,infracfg_ao");
	if (IS_ERR(p->infra))
		return PTR_ERR(p->infra);
	p->owner = IDLE;
	mutex_init(&p->lock);
	chip->ops = &ops;
	platform_set_drvdata(pdev, p);
	return devm_pwmchip_add(&pdev->dev, chip);
}

static void j10_pwm_stop(struct platform_device *pdev)
{
	struct j10_pwm *p = platform_get_drvdata(pdev);

	mutex_lock(&p->lock);
	p->gone = true;
	if (p->owner != IDLE)
		end(p, p->owner);
	mutex_unlock(&p->lock);
}

static const struct of_device_id matches[] = {
	{ .compatible = "xiaomi,cezanne-pwm" }, {}
};
MODULE_DEVICE_TABLE(of, matches);
static struct platform_driver j10_pwm_driver = {
	.driver = { .name = "j10-pwm", .of_match_table = matches,
		    .suppress_bind_attrs = true },
	.probe = j10_pwm_probe,
	.remove = j10_pwm_stop,
	.shutdown = j10_pwm_stop,
};
module_platform_driver(j10_pwm_driver);
MODULE_IMPORT_NS("PWM");
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne PWM0 IR and PWM2 finite motor pulses");
