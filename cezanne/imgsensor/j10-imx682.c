// SPDX-License-Identifier: GPL-2.0-only
/*
 * Xiaomi Cezanne MT6885 MAIN sensor identification. Pin and voltage order
 * follow stock imgsensor/src/mt6885/camera_hw/imgsensor_cfg_table.c.
 * Only combined address/byte reads are sent to the sensor.
 */
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/pinctrl/consumer.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>

#include "imx682-id.h"

#define J10_MAIN	"/i2c2@11D01000/camera_main@34"
#define J10_TOP		"/topckgen@10000000"
#define J10_SENINF	"/seninf_top@1a004000"
#define J10_CAM		"/kd_camera_hw1@1a004000"
#define J10_FAN		"/i2c7@11D03000/onsemi,ldo@35/on,fan53870@"
#define J10_IO		"/pwrap@10026000/mt6359-pmic/mt6359regulator/ldo_vcamio"

static const struct {
	const char *consumer;
	const char *node;
	const char *name;
} supplies[] = {
	[MAIN_AVDD] = { "cam0_vcama", J10_FAN "4", "fan53870-l5" },
	[MAIN_DOVDD] = { "cam0_vcamio", J10_IO, "vcamio" },
	[MAIN_DVDD] = { "cam0_vcamd", J10_FAN "2", "fan53870-l3" },
};

struct j10_cam {
	struct device *dev;
	struct regmap *top, *pll;
	void __iomem *gpio;
	struct gpio_desc *rst, *pdn;
	struct pinctrl *pctl;
	struct pinctrl_state *mclk[2];
	struct regulator *supply[MAIN_RAILS];
	bool enabled[MAIN_RAILS];
	struct i2c_client *client;
};

static int tg_read(struct j10_cam *c, unsigned int *cfg)
{
	return regmap_read(c->top, TG_CFG, cfg);
}

static int tg_write(struct j10_cam *c, unsigned int reg, unsigned int bits)
{
	return regmap_write(c->top, reg, bits);
}

static int check_source(struct j10_cam *c)
{
	unsigned int con0, con1, con3;
	int ret;

	ret = regmap_read(c->pll, 0x308, &con0);
	if (!ret)
		ret = regmap_read(c->pll, 0x30c, &con1);
	if (!ret)
		ret = regmap_read(c->pll, 0x314, &con3);
	if (ret)
		return ret;
	ret = j10_check_pll(con0, con1, con3);
	if (ret)
		dev_err(c->dev, "UNIVPLL not ready: %08x %08x %08x\n", con0, con1, con3);
	return ret;
}

/* GPIO status mirrors are read-only here. Only GPIO and pinctrl drivers
 * program this block. Offsets follow pinctrl-mt6885.c.
 */
static unsigned int pin_mode(struct j10_cam *c, unsigned int pin)
{
	u32 mode = readl(c->gpio + 0x300 + (pin / 8) * 0x10);

	return (mode >> (4 * (pin % 8))) & 0xf;
}

static int drive(struct j10_cam *c, struct gpio_desc *desc, int pin, int high)
{
	int ret = gpiod_direction_output_raw(desc, high);
	u32 bit = BIT(pin - 128);

	if (ret)
		return ret;
	if (pin_mode(c, pin) || !(readl(c->gpio + 0x040) & bit) ||
	    !!(readl(c->gpio + 0x140) & bit) != high)
		return -EIO;
	return 0;
}

static int set_reset(struct j10_cam *c, int high)
{
	return drive(c, c->rst, 145, high);
}

static int set_pdn(struct j10_cam *c, int high)
{
	return drive(c, c->pdn, 133, high);
}

static int get_mclk_pin(struct j10_cam *c)
{
	return pin_mode(c, 149);
}

static int set_mclk_pin(struct j10_cam *c, int enabled)
{
	int ret = pinctrl_select_state(c->pctl, c->mclk[enabled]);

	if (ret)
		return ret;
	return pin_mode(c, 149) == enabled ? 0 : -EIO;
}

static int voltage(struct regulator *r, int uv)
{
	int actual = regulator_get_voltage(r);

	return actual < 0 ? actual : actual == uv ? 0 : -ERANGE;
}

static int set_supply(struct j10_cam *c, enum j10_rail rail, int uv)
{
	struct regulator *r = c->supply[rail];
	int ret = regulator_is_enabled(r);

	if (ret)
		return ret < 0 ? ret : -EBUSY;
	ret = regulator_set_voltage(r, uv, uv);
	return ret ?: voltage(r, uv);
}

static int enable_supply(struct j10_cam *c, enum j10_rail rail)
{
	int ret = regulator_enable(c->supply[rail]);

	if (!ret)
		c->enabled[rail] = true;
	return ret;
}

static int verify_supply(struct j10_cam *c, enum j10_rail rail, int uv)
{
	struct regulator *r = c->supply[rail];
	int ret = regulator_is_enabled(r);

	if (ret <= 0)
		return ret ?: -EIO;
	return voltage(r, uv);
}

static int disable_supply(struct j10_cam *c, enum j10_rail rail)
{
	struct regulator *r = c->supply[rail];
	int ret;

	if (c->enabled[rail]) {
		ret = regulator_disable(r);
		if (ret) {
			dev_err(c->dev, "disable %s: %d\n", supplies[rail].consumer, ret);
			return ret;
		}
		c->enabled[rail] = false;
	}
	ret = regulator_is_enabled(r);
	if (ret)
		dev_err(c->dev, "shutdown check %s: %d\n", supplies[rail].consumer, ret);
	return ret > 0 ? -EIO : ret;
}

static int lock_bus(struct j10_cam *c)
{
	if (!i2c_trylock_bus(c->client->adapter, I2C_LOCK_ROOT_ADAPTER))
		return -EBUSY;
	if (pin_mode(c, 141) != 1 || pin_mode(c, 142) != 1) {
		i2c_unlock_bus(c->client->adapter, I2C_LOCK_ROOT_ADAPTER);
		return -EHOSTDOWN;
	}
	return 0;
}

static void unlock_bus(struct j10_cam *c)
{
	i2c_unlock_bus(c->client->adapter, I2C_LOCK_ROOT_ADAPTER);
}

static int read_reg_byte(struct j10_cam *c, unsigned int reg, unsigned char *val)
{
	unsigned char addr[] = { reg >> 8, reg & 0xff };
	struct i2c_msg msgs[] = {
		{ .addr = c->client->addr, .len = 2, .buf = addr },
		{ .addr = c->client->addr, .flags = I2C_M_RD, .len = 1, .buf = val },
	};

	if (reg != 0x0016 && reg != 0x0017)
		return -EINVAL;
	return __i2c_transfer(c->client->adapter, msgs, ARRAY_SIZE(msgs));
}

static void wait_ms(struct j10_cam *c, unsigned int delay)
{
	usleep_range(delay * 1000, delay * 1000 + 300);
}

static bool node_is(struct device_node *np, const char *path)
{
	struct device_node *expected = of_find_node_by_path(path);
	bool match = np && np == expected;

	of_node_put(expected);
	return match;
}

static bool value_is(struct device_node *np, const char *prop, u32 expected)
{
	u32 value;

	return of_property_count_u32_elems(np, prop) == 1 &&
		!of_property_read_u32(np, prop, &value) && value == expected;
}

static bool string_is(struct device_node *np, const char *prop, const char *expected)
{
	const char *s;

	return !of_property_read_string(np, prop, &s) && !strcmp(s, expected);
}

static int claim_bus(struct j10_cam *c)
{
	struct device_node *sensor = of_find_node_by_path(J10_MAIN);
	struct device_node *bus = sensor ? of_get_parent(sensor) : NULL;
	struct i2c_adapter *adapter;
	int ret = -ENODEV;

	if (!sensor || !bus || !of_device_is_available(sensor) ||
	    !of_device_is_compatible(sensor, "mediatek,camera_main") ||
	    !value_is(sensor, "reg", 0x34) ||
	    !of_device_is_compatible(bus, "mediatek,mt6873-i2c") ||
	    !value_is(bus, "id", 2) || !value_is(bus, "clock-frequency", 400000) ||
	    !value_is(bus, "ch-offset-i2c", 0x100) ||
	    !value_is(bus, "scl-gpio-id", 141) || !value_is(bus, "sda-gpio-id", 142))
		goto put;
	adapter = of_get_i2c_adapter_by_node(bus);
	if (!adapter)
		goto put;
	if (adapter->nr == 2 && i2c_check_functionality(adapter, I2C_FUNC_I2C)) {
		/* 0x34 is the legacy write ID. Reserve the actual 7-bit
		 * address without modifying the placeholder client.
		 */
		c->client = devm_i2c_new_dummy_device(c->dev, adapter, IMX682_ADDR);
		ret = PTR_ERR_OR_ZERO(c->client);
	}
	i2c_put_adapter(adapter);
put:
	of_node_put(bus);
	of_node_put(sensor);
	return ret;
}

static int claim_supply(struct j10_cam *c, int i)
{
	struct regulator *r;
	struct device_node *np;
	char prop[32];
	int ret;

	snprintf(prop, sizeof(prop), "%s-supply", supplies[i].consumer);
	np = of_parse_phandle(c->dev->of_node, prop, 0);
	if (!np)
		return -ENODEV;
	ret = node_is(np, supplies[i].node) &&
		string_is(np, "regulator-name", supplies[i].name) &&
		(i != MAIN_DOVDD || string_is(np, "regulator-compatible", "ldo-vcamio"))
		? 0 : -EINVAL;
	of_node_put(np);
	if (ret)
		return ret;
	/* Exclusive acquisition inherits a boot-enabled rail as an outstanding
	 * enable count. Check with a non-owning reference before claiming it.
	 */
	r = regulator_get_optional(c->dev, supplies[i].consumer);
	if (IS_ERR(r))
		return PTR_ERR(r);
	ret = regulator_is_enabled(r);
	regulator_put(r);
	if (ret)
		return ret > 0 ? -EBUSY : ret;
	r = devm_regulator_get_exclusive(c->dev, supplies[i].consumer);
	if (IS_ERR(r))
		return PTR_ERR(r);
	c->supply[i] = r;
	ret = regulator_is_supported_voltage(r, j10_uv[i], j10_uv[i]);
	return ret > 0 ? 0 : ret ?: -ERANGE;
}

static bool region_is(struct device_node *np, resource_size_t start, resource_size_t size)
{
	struct resource r;

	return np && !of_address_to_resource(np, 0, &r) &&
		r.start == start && resource_size(&r) == size;
}

static int check_clock(struct device_node *sen, const char *name, unsigned int index)
{
	struct of_phandle_args spec;
	struct clk *clk;
	int i, ret;

	i = of_property_match_string(sen, "clock-names", name);
	if (i < 0)
		return i;
	ret = of_parse_phandle_with_args(sen, "clocks", "#clock-cells", i, &spec);
	if (ret)
		return ret;
	ret = -EINVAL;
	if (spec.args_count != 1 || spec.args[0] != index ||
	    !node_is(spec.np, J10_TOP) ||
	    !of_device_is_compatible(spec.np, "mediatek,topckgen") ||
	    !region_is(spec.np, 0x10000000, 0x1000))
		goto put;
	/* The J10 PMIC provider handles only a few TOPCKGEN clocks. Refuse
	 * this private lease if a CCF provider now owns either camera clock.
	 */
	clk = of_clk_get_from_provider(&spec);
	if (!IS_ERR(clk)) {
		clk_put(clk);
		ret = -EBUSY;
	} else {
		ret = PTR_ERR(clk);
		if (ret == -ENOENT)
			ret = 0;
	}
put:
	of_node_put(spec.np);
	return ret;
}

static int acquire_maps(struct j10_cam *c)
{
	struct device_node *np;
	unsigned int cfg;
	int ret;

	np = of_find_node_by_path(J10_SENINF);
	if (!np)
		return -ENODEV;
	ret = check_clock(np, "TOP_MUX_CAMTG", 23);
	if (!ret)
		ret = check_clock(np, "TOP_UNIVP_192M_D8", 153);
	of_node_put(np);
	if (ret)
		return ret;
	np = of_find_node_by_path(J10_TOP);
	if (!np)
		return -ENODEV;
	c->top = syscon_node_to_regmap(np);
	of_node_put(np);
	if (IS_ERR(c->top))
		return PTR_ERR(c->top);
	np = of_find_node_by_path("/apmixed@1000c000");
	if (!region_is(np, 0x1000c000, 0xe00) ||
	    !of_device_is_compatible(np, "mediatek,apmixed")) {
		of_node_put(np);
		return -EINVAL;
	}
	c->pll = syscon_node_to_regmap(np);
	of_node_put(np);
	if (IS_ERR(c->pll))
		return PTR_ERR(c->pll);
	np = of_find_node_by_path("/gpio@10005000");
	if (!region_is(np, 0x10005000, 0x1000) ||
	    !of_device_is_compatible(np, "mediatek,gpio")) {
		of_node_put(np);
		return -EINVAL;
	}
	of_node_put(np);
	c->gpio = devm_ioremap(c->dev, 0x10005000, 0x1000);
	if (!c->gpio)
		return -ENOMEM;
	ret = tg_read(c, &cfg);
	if (ret)
		return ret;
	dev_info(c->dev, "CAMTG1=%#x SCL/SDA=%u/%u RST/PDN/MCLK=%u/%u/%u latch=%lx\n",
		 cfg & (MAIN_TG_PD | MAIN_TG_SEL), pin_mode(c, 141), pin_mode(c, 142),
		 pin_mode(c, 145), pin_mode(c, 133), pin_mode(c, 149),
		 readl(c->gpio + 0x140) & (BIT(17) | BIT(5) | BIT(21)));
	if ((!(cfg & MAIN_TG_PD) &&
	     ((cfg & MAIN_TG_SEL) != MAIN_TG_24 || get_mclk_pin(c) != 1)) ||
	    pin_mode(c, 145) || pin_mode(c, 133) ||
	    pin_mode(c, 149) > 1 || pin_mode(c, 141) != 1 || pin_mode(c, 142) != 1 ||
	    (readl(c->gpio + 0x140) & (BIT(17) | BIT(5) | BIT(21))))
		return -EBUSY;
	ret = check_source(c);
	if (!ret && !(cfg & MAIN_TG_PD))
		dev_info(c->dev, "inheriting CAMTG1 24 MHz, clock registers read-only\n");
	return ret;
}

static bool gpio_is(struct device_node *np, const char *prop, unsigned int pin)
{
	struct of_phandle_args args;
	bool ok;

	if (of_parse_phandle_with_args(np, prop, "#gpio-cells", 0, &args))
		return false;
	ok = args.args_count == 2 && args.args[0] == pin && !args.args[1] &&
		node_is(args.np, "/pinctrl") &&
		of_device_is_compatible(args.np, "mediatek,mt6885-pinctrl");
	of_node_put(args.np);
	return ok;
}

static bool mclk_is(struct device_node *cam, const char *name, int mode)
{
	struct device_node *state, *pin;
	int index = of_property_match_string(cam, "pinctrl-names", name);
	char prop[24];
	bool ok;

	if (index < 0)
		return false;
	snprintf(prop, sizeof(prop), "pinctrl-%d", index);
	if (of_property_count_u32_elems(cam, prop) != 1)
		return false;
	state = of_parse_phandle(cam, prop, 0);
	if (!state)
		return false;
	pin = of_get_child_by_name(state, "pins_cmd_dat");
	ok = pin && of_get_available_child_count(state) == 1 &&
		node_is(state, mode ? "/pinctrl/camera_pins_cam0_mclk_4ma" :
				      "/pinctrl/camera_pins_cam0_mclk_off") &&
		value_is(pin, "pinmux", 0x9500 | mode) &&
		value_is(pin, "drive-strength", 1) &&
		!of_property_present(pin, "output-high") &&
		!of_property_present(pin, "output-low");
	of_node_put(pin);
	of_node_put(state);
	return ok;
}

static int claim_pins(struct j10_cam *c)
{
	struct device *dev = c->dev;
	static const char *const states[] = { "cam0_mclk_off", "cam0_mclk_4mA" };
	int i;

	if (!gpio_is(dev->of_node, "cam0-reset-gpios", 145) ||
	    !gpio_is(dev->of_node, "cam0-pdn-gpios", 133))
		return -EINVAL;
	c->pctl = devm_pinctrl_get(dev);
	if (IS_ERR(c->pctl))
		return PTR_ERR(c->pctl);
	for (i = 0; i < 2; i++) {
		if (!mclk_is(dev->of_node, states[i], i))
			return -EINVAL;
		c->mclk[i] = pinctrl_lookup_state(c->pctl, states[i]);
		if (IS_ERR(c->mclk[i]))
			return PTR_ERR(c->mclk[i]);
	}
	c->rst = devm_gpiod_get(dev, "cam0-reset", GPIOD_ASIS);
	if (IS_ERR(c->rst))
		return PTR_ERR(c->rst);
	c->pdn = devm_gpiod_get(dev, "cam0-pdn", GPIOD_ASIS);
	return PTR_ERR_OR_ZERO(c->pdn);
}

static int __init j10_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct j10_cam c = { .dev = dev };
	struct j10_result result = {};
	const char *stage = "sensor address";
	void *group;
	int i, ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885") ||
	    !node_is(dev->of_node, J10_CAM) ||
	    !string_is(dev->of_node, "cam0_enable_sensor", "imx682sunny_mipi_raw"))
		return -ENODEV;
	group = devres_open_group(dev, NULL, GFP_KERNEL);
	if (!group)
		return -ENOMEM;
	ret = claim_bus(&c);
	if (ret)
		goto out;
	stage = "clock and idle pads";
	ret = acquire_maps(&c);
	if (ret)
		goto out;
	for (i = 0; i < MAIN_RAILS; i++) {
		stage = supplies[i].consumer;
		ret = claim_supply(&c, i);
		if (ret)
			goto out;
	}
	stage = "pin claims";
	ret = claim_pins(&c);
	if (ret)
		goto out;
	ret = j10_identify(&c, &result);
	stage = result.stage;
	if (result.read_complete)
		dev_info(dev, "MAIN i2c-2@1a reg 0016:0017 = %04x\n", result.id);
out:
	devres_release_group(dev, group);
	if (ret)
		return dev_err_probe(dev, ret, "IMX682 failed at %s (teardown=%d)\n",
				     stage, result.cleanup_error);
	dev_info(dev, "IMX682 ID validated, clock restored, all three supplies off\n");
	return 0;
}

static const struct of_device_id j10_match[] = {
	{ .compatible = "mediatek,imgsensor" },
	{}
};

static struct platform_driver j10_driver = {
	.driver = { .name = "j10-imx682", .of_match_table = j10_match },
};

/* Synchronous and non-deferrable. No HAL interface, sysfs re-trigger,
 * fallback ID or background work. Retry by unloading and reloading.
 */
module_platform_driver_probe(j10_driver, j10_probe);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 IMX682 MAIN sensor identification");
