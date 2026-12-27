// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne GT9896: Yellowstone packet layout and addresses from J10. */
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/input/mt.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>
#include <linux/unaligned.h>

#define MAX_CONTACTS 10
#define POINT_SIZE 8
#define REG_PID 0x4022
#define REG_EVENT 0x4180

struct cez_touch {
	struct i2c_client *client;
	struct input_dev *input;
};

static int ts_read(struct i2c_client *c, u16 reg, u8 *data, u16 len)
{
	u8 addr[] = { reg >> 8, reg };
	struct i2c_msg msgs[] = {
		{ .addr = c->addr, .buf = addr, .len = 2 },
		{ .addr = c->addr, .flags = I2C_M_RD, .buf = data, .len = len },
	};
	int n = i2c_transfer(c->adapter, msgs, ARRAY_SIZE(msgs));

	return n == 2 ? 0 : (n < 0 ? n : -EIO);
}

static int ts_ack(struct i2c_client *c)
{
	u8 ack[] = { REG_EVENT >> 8, REG_EVENT & 0xff, 0 };
	int ret = i2c_master_send(c, ack, sizeof(ack));

	return ret == sizeof(ack) ? 0 : (ret < 0 ? ret : -EIO);
}

static bool valid_sum(const u8 *p, int len)
{
	u16 sum = 0;

	while (len--)
		sum += *p++;
	return sum == get_unaligned_be16(p);
}

static irqreturn_t ts_irq(int irq, void *arg)
{
	struct cez_touch *ts = arg;
	struct input_dev *in = ts->input;
	struct i2c_client *c = ts->client;
	u8 report[11 + MAX_CONTACTS * POINT_SIZE];
	int i, count, len;
	unsigned int seen = 0;

	if (ts_read(c, REG_EVENT, report, 19))
		return IRQ_HANDLED;
	if (!(report[0] & 0x80))
		goto ack;
	count = report[2] & 15;
	if (count > MAX_CONTACTS)
		goto ack;
	len = count * POINT_SIZE;
	if (count > 1 && ts_read(c, REG_EVENT + 19, report + 19, len - POINT_SIZE))
		goto ack;
	if (!valid_sum(report, 6) || (count && !valid_sum(report + 8, len))) {
		dev_warn_ratelimited(&c->dev, "invalid touch checksum, count=%d\n", count);
		goto ack;
	}
	for (i = 0; i < count; i++) {
		u8 *p = report + 8 + i * POINT_SIZE;

		p[0] >>= 4;
		if (p[0] >= MAX_CONTACTS || (seen & BIT(p[0])) ||
		    get_unaligned_be16(p + 2) > 1079 || get_unaligned_be16(p + 4) > 2399)
			goto ack;
		seen |= BIT(p[0]);
	}
	for (i = 0; i < count; i++) {
		u8 *p = report + 8 + i * POINT_SIZE;

		input_mt_slot(in, p[0]);
		input_mt_report_slot_state(in, MT_TOOL_FINGER, true);
		input_report_abs(in, ABS_MT_POSITION_X, get_unaligned_be16(p + 2));
		input_report_abs(in, ABS_MT_POSITION_Y, get_unaligned_be16(p + 4));
		input_report_abs(in, ABS_MT_TOUCH_MAJOR, min_t(u16, 255, get_unaligned_be16(p + 6)));
	}
	input_mt_sync_frame(in);
	input_sync(in);
ack:
	if (ts_ack(c))
		dev_warn_ratelimited(&c->dev, "event ack failed\n");
	return IRQ_HANDLED;
}

/* The J10 package contains a single Yellowstone register table.
 * Inspect the running flash version; never erase or flash in probe.
 */
static int check_files(struct i2c_client *c, const u8 *pid)
{
	const struct firmware *cfg, *fw;
	const u8 *p;
	u8 vid[4], sum = 0;
	u16 check = 0;
	int ret, i;

	ret = request_firmware(&cfg, "goodix_gt9896_cfg_J10.bin", &c->dev);
	if (ret)
		return ret;
	p = cfg->data;
	for (i = 5; i < cfg->size; i++)
		sum += p[i];
	if (cfg->size != 1104 || sum != p[4] || get_unaligned_le32(p) != cfg->size ||
	    memcmp(p + 39, pid, 4) || get_unaligned_le16(p + 0x52) != REG_PID ||
	    get_unaligned_le16(p + 0x72) != REG_EVENT)
		ret = -EINVAL;
	else
		ret = ts_read(c, get_unaligned_le16(p + 0x56), vid, sizeof(vid));
	release_firmware(cfg);
	if (ret)
		return ret;
	ret = request_firmware(&fw, "goodix_gt9896_fw_J10.bin", &c->dev);
	if (ret)
		return ret;
	p = fw->data;
	for (i = 6; i < fw->size; i++)
		check += p[i];
	if (fw->size != 96512 || get_unaligned_be32(p) != fw->size - 6 ||
	    get_unaligned_be16(p + 4) != check || memcmp(p + 15, pid, 4))
		ret = -EINVAL;
	else
		dev_info(&c->dev, "J10 verified, IC=%4ph file=%4ph match=%d\n",
			 vid, p + 23, !memcmp(vid, p + 23, 4));
	release_firmware(fw);
	return ret;
}

static void ts_power_off(void *supply)
{
	regulator_disable(supply);
}

static int ts_probe(struct i2c_client *c)
{
	struct device *dev = &c->dev;
	struct gpio_desc *reset, *intr;
	struct cez_touch *ts;
	struct input_dev *in;
	struct regulator *avdd;
	u8 pid[4];
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") || c->irq <= 0)
		return -ENODEV;
	avdd = devm_regulator_get_optional(dev, "vtouch");
	if (IS_ERR(avdd))
		return dev_err_probe(dev, PTR_ERR(avdd), "vtouch supply\n");
	ret = regulator_set_voltage(avdd, 3000000, 3000000);
	if (!ret)
		ret = regulator_enable(avdd);
	if (ret)
		return dev_err_probe(dev, ret, "vtouch enable\n");
	ret = devm_add_action_or_reset(dev, ts_power_off, avdd);
	if (ret)
		return ret;
	msleep(10);
	dev_info(dev, "vtouch %d uV\n", regulator_get_voltage(avdd));
	reset = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(reset))
		return dev_err_probe(dev, PTR_ERR(reset), "reset GPIO\n");
	intr = devm_gpiod_get(dev, "irq", GPIOD_IN);
	if (IS_ERR(intr))
		return dev_err_probe(dev, PTR_ERR(intr), "interrupt GPIO\n");
	/* Stock VTP is always-on. Reset only the touch controller. */
	gpiod_set_value_cansleep(reset, 0);
	usleep_range(2000, 2500);
	gpiod_set_value_cansleep(reset, 1);
	msleep(100);
	ret = ts_read(c, REG_PID, pid, sizeof(pid));
	if (ret)
		return ret;
	dev_info(dev, "GT9896 PID=%4ph irq=%d\n", pid, c->irq);
	if (memcmp(pid, "9896", 4))
		return -ENODEV;
	ret = check_files(c, pid);
	if (ret)
		return dev_err_probe(dev, ret, "Goodix wake/version\n");
	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	in = devm_input_allocate_device(dev);
	if (!ts || !in)
		return -ENOMEM;
	ts->client = c;
	ts->input = in;
	in->name = "goodix_ts";
	in->id.bustype = BUS_I2C;
	input_set_abs_params(in, ABS_MT_POSITION_X, 0, 1079, 0, 0);
	input_set_abs_params(in, ABS_MT_POSITION_Y, 0, 2399, 0, 0);
	input_set_abs_params(in, ABS_MT_TOUCH_MAJOR, 0, 255, 0, 0);
	ret = input_mt_init_slots(in, MAX_CONTACTS, INPUT_MT_DIRECT | INPUT_MT_DROP_UNUSED);
	if (ret)
		return ret;
	ret = input_register_device(in);
	if (ret)
		return ret;
	ret = ts_ack(c);
	if (ret)
		return ret;
	return devm_request_threaded_irq(dev, c->irq, NULL, ts_irq,
			IRQF_ONESHOT | IRQF_TRIGGER_FALLING, "cez-gt9896", ts);
}

static const struct of_device_id ids[] = {
	{ .compatible = "goodix,gt9896" }, {}
};
MODULE_DEVICE_TABLE(of, ids);
static struct i2c_driver driver_gt = {
	.driver = { .name = "cez-gt9896", .of_match_table = ids },
	.probe = ts_probe,
};
module_i2c_driver(driver_gt);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne GT9896 multitouch");
