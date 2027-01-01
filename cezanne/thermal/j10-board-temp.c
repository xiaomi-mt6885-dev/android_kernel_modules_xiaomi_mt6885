// SPDX-License-Identifier: GPL-2.0-only
/* J10 board and MT6360 thermal measurements. No SoC trip programming. */
#include <linux/iio/consumer.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/thermal.h>

#include "j10-ntc.h"
#include "j10-charger-temp.h"

struct j10_sensor {
	const char *zone;
	const char *channel;
	unsigned int index;
	int (*convert_raw)(int raw, int *mc);
	int recheck_mc;
};

static const struct j10_sensor j10_sensors[] = {
	{ "mtktsAP", "thermistor-ch0", 0 },
	{ "mtktsbtsmdpa", "thermistor-ch1", 1 },
	{ "mtktsbtsnrpa", "thermistor-ch2", 2 },
	{ "conn_therm", "ts", 10, j10_connector_mc, 80000 },
	{ "mtktscharger", "temp-jc", 8, j10_junction_mc, 120000 },
};

struct j10_input {
	const struct j10_sensor *sensor;
	struct iio_channel *chan;
};

static int j10_get_temp(struct thermal_zone_device *tz, int *temp)
{
	struct j10_input *input = thermal_zone_device_priv(tz);
	const struct j10_sensor *sensor = input->sensor;
	int ret, value, mc, attempt;

	if (!sensor->convert_raw) {
		ret = iio_read_channel_processed(input->chan, &value);
		return ret < 0 ? ret : j10_temperature(value, temp);
	}

	/* Stock TEMP_JC subtracts 80 C after scaling. Using the generic
	 * processed channel would subtract 80 counts before scaling.
	 * Retry anomalous readings without replacing persistent heat with
	 * a cached temperature or reporting a failed sensor as 25 C.
	 */
	for (attempt = 0; attempt < 4; attempt++) {
		ret = iio_read_channel_raw(input->chan, &value);
		if (ret < 0)
			return ret;
		ret = sensor->convert_raw(value, &mc);
		if (!ret && mc < sensor->recheck_mc)
			break;
	}
	if (ret)
		return ret;
	*temp = mc;
	return 0;
}

static const struct thermal_zone_device_ops j10_ops = {
	.get_temp = j10_get_temp,
};

static void j10_unregister(void *data)
{
	thermal_zone_device_unregister(data);
}

static int j10_board_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	const struct j10_sensor *sensor = of_device_get_match_data(dev);
	struct thermal_zone_device *tz;
	struct of_phandle_args args;
	struct j10_input *input;
	bool valid;
	int ret;

	if (!sensor || !of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;

	if (of_count_phandle_with_args(dev->of_node, "io-channels",
				       "#io-channel-cells") != 1 ||
	    of_property_count_strings(dev->of_node, "io-channel-names") != 1 ||
	    of_property_match_string(dev->of_node, "io-channel-names",
				     sensor->channel) != 0)
		return -EINVAL;

	ret = of_parse_phandle_with_args(dev->of_node, "io-channels",
					 "#io-channel-cells", 0, &args);
	if (ret)
		return ret;
	valid = args.args_count == 1 && args.args[0] == sensor->index;
	if (sensor->convert_raw)
		valid = valid && of_node_name_eq(args.np, "adc") &&
			of_device_is_compatible(args.np, "mediatek,mt6360-adc");
	else
		valid = valid && of_node_name_eq(args.np, "auxadc") &&
			of_device_is_compatible(args.np, "mediatek,mt6768-auxadc");
	of_node_put(args.np);
	if (!valid)
		return -EINVAL;

	input = devm_kzalloc(dev, sizeof(*input), GFP_KERNEL);
	if (!input)
		return -ENOMEM;
	input->sensor = sensor;
	input->chan = devm_iio_channel_get(dev, sensor->channel);
	if (IS_ERR(input->chan))
		return dev_err_probe(dev, PTR_ERR(input->chan),
				     "missing ADC for %s\n", sensor->zone);

	tz = thermal_zone_device_register_with_trips(sensor->zone, NULL, 0,
						    input, &j10_ops, NULL, 0, 0);
	if (IS_ERR(tz))
		return PTR_ERR(tz);
	ret = devm_add_action_or_reset(dev, j10_unregister, tz);
	if (ret)
		return ret;
	return thermal_zone_device_enable(tz);
}

static const struct of_device_id j10_board_of[] = {
	{ .compatible = "mediatek,mtboard-thermistor1", .data = &j10_sensors[0] },
	{ .compatible = "mediatek,mtboard-thermistor2", .data = &j10_sensors[1] },
	{ .compatible = "mediatek,mtboard-thermistor3", .data = &j10_sensors[2] },
	{ .compatible = "xiaomi,cezanne-usb-temp", .data = &j10_sensors[3] },
	{ .compatible = "xiaomi,cezanne-charger-temp", .data = &j10_sensors[4] },
	{}
};
MODULE_DEVICE_TABLE(of, j10_board_of);

static struct platform_driver j10_board_driver = {
	.probe = j10_board_probe,
	.driver = {
		.name = "j10-board-temp",
		.of_match_table = j10_board_of,
	},
};
module_platform_driver(j10_board_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne board, USB connector and charger temperatures");
