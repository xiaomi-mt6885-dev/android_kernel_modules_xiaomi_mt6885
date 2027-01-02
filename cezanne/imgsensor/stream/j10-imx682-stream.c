// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne MAIN V4L2 source. Activated only by a linked receiver. */
#include <linux/of_graph.h>
#include <media/v4l2-async.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-subdev.h>
#include "board.h"
#include "preview.h"

struct main_sensor {
	struct stream stream;
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct v4l2_mbus_config bus;
	struct wakeup_source *wake;
};

static void reacquire(struct j10_cam *c)
{
	i2c_lock_bus(c->client->adapter, I2C_LOCK_ROOT_ADAPTER);
}

static int sensor_write(struct j10_cam *c, unsigned int addr, unsigned char value)
{
	u8 buf[] = { addr >> 8, addr, value };
	struct i2c_msg msg = { .addr = IMX682_ADDR, .buf = buf, .len = 3 };
	int ret = __i2c_transfer(c->client->adapter, &msg, 1);

	return ret < 0 ? ret : ret == 1 ? 0 : -EIO;
}

static int read_byte_at(struct j10_cam *c, u16 target, u16 reg, u8 *value)
{
	u8 cmd[] = { reg >> 8, reg };
	struct i2c_msg msgs[] = {
		{ .addr = target, .buf = cmd, .len = 2 },
		{ .addr = target, .flags = I2C_M_RD, .buf = value, .len = 1 },
	};
	int ret = __i2c_transfer(c->client->adapter, msgs, ARRAY_SIZE(msgs));

	return ret < 0 ? ret : ret == 2 ? 0 : -EIO;
}

static int sensor_read(struct j10_cam *c, unsigned int addr, unsigned char *value)
{
	return read_byte_at(c, IMX682_ADDR, addr, value);
}

static int eeprom_read(struct j10_cam *c, unsigned int addr, unsigned char *value)
{
	if (addr < 0x0de2 || addr >= 0x0de8 + 504)
		return -EINVAL;
	return read_byte_at(c, 0x50, addr, value);
}

static int enable(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
		  u32 pad, u64 mask)
{
	struct main_sensor *m = container_of(sd, struct main_sensor, sd);
	struct media_pad *peer;
	struct v4l2_subdev *receiver;
	struct j10_cam *c = &m->stream.cam;
	int ret;

	if (pad || mask != 1 || !sd->v4l2_dev || !sd->v4l2_dev->mdev)
		return -ENOLINK;
	peer = media_pad_remote_pad_unique(&m->pad);
	if (IS_ERR_OR_NULL(peer) || !(peer->flags & MEDIA_PAD_FL_SINK) ||
	    !is_media_entity_v4l2_subdev(peer->entity))
		return -ENOLINK;
	receiver = media_entity_to_v4l2_subdev(peer->entity);
	if (!receiver->dev || !node_is(receiver->dev->of_node, J10_SENINF))
		return -ENOLINK;
	/* A dormant subdevice may outlive firmware handoff or a suspend cycle. */
	if (m->stream.live || pin_mode(c, 145) || pin_mode(c, 133) ||
	    pin_mode(c, 141) != 1 || pin_mode(c, 142) != 1 ||
	    (readl(c->gpio + 0x140) & (BIT(17) | BIT(5) | BIT(21))))
		return -EBUSY;
	__pm_stay_awake(m->wake);
	ret = start_sensor(&m->stream);
	if (ret)
		__pm_relax(m->wake);
	return ret;
}

static int disable(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
		   u32 pad, u64 mask)
{
	struct main_sensor *m = container_of(sd, struct main_sensor, sd);
	int ret;

	if (pad || mask != 1)
		return -EINVAL;
	if (!m->stream.live)
		return 0;
	ret = stop_sensor(&m->stream);
	__pm_relax(m->wake);
	return ret;
}

static const struct v4l2_mbus_framefmt native = {
	.code = MEDIA_BUS_FMT_SRGGB10_1X10,
	.width = 4624, .height = 3472,
	.field = V4L2_FIELD_NONE,
	.colorspace = V4L2_COLORSPACE_RAW,
};

static int set_format(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
		      struct v4l2_subdev_format *fmt)
{
	if (fmt->pad || fmt->stream)
		return -EINVAL;
	fmt->format = native;
	*v4l2_subdev_state_get_format(state, 0) = native;
	return 0;
}

static int init_state(struct v4l2_subdev *sd, struct v4l2_subdev_state *state)
{
	*v4l2_subdev_state_get_format(state, 0) = native;
	return 0;
}

static int enum_code(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
		     struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->pad || code->index || code->stream)
		return -EINVAL;
	code->code = native.code;
	return 0;
}

static int enum_size(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
		     struct v4l2_subdev_frame_size_enum *size)
{
	if (size->pad || size->index || size->stream || size->code != native.code)
		return -EINVAL;
	size->min_width = size->max_width = native.width;
	size->min_height = size->max_height = native.height;
	return 0;
}

static int interval(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,
		    struct v4l2_subdev_frame_interval *fi)
{
	if (fi->pad || fi->stream)
		return -EINVAL;
	fi->interval = (struct v4l2_fract){ 1, 30 };
	return 0;
}

static int bus_config(struct v4l2_subdev *sd, unsigned int pad,
		      struct v4l2_mbus_config *config)
{
	if (pad)
		return -EINVAL;
	*config = container_of(sd, struct main_sensor, sd)->bus;
	return 0;
}

static const struct v4l2_subdev_internal_ops internal_ops = { .init_state = init_state };
static const struct v4l2_subdev_video_ops video_ops = {
	.s_stream = v4l2_subdev_s_stream_helper,
};
static const struct v4l2_subdev_pad_ops pad_ops = {
	.enum_mbus_code = enum_code,
	.enum_frame_size = enum_size,
	.get_frame_interval = interval,
	.get_mbus_config = bus_config,
	.set_fmt = set_format,
	.get_fmt = v4l2_subdev_get_fmt,
	.enable_streams = enable,
	.disable_streams = disable,
};
static const struct v4l2_subdev_ops ops = { .video = &video_ops, .pad = &pad_ops };

static bool valid_trios(struct device_node *ep, struct v4l2_fwnode_endpoint *cfg)
{
	u32 lanes[3];
	unsigned int i, used = 0;

	if (!of_device_is_available(ep) ||
	    !value_is(ep, "bus-type", V4L2_FWNODE_BUS_TYPE_CSI2_CPHY) ||
	    of_property_count_u32_elems(ep, "data-lanes") != ARRAY_SIZE(lanes) ||
	    of_property_read_u32_array(ep, "data-lanes", lanes, ARRAY_SIZE(lanes)))
		return false;
	for (i = 0; i < ARRAY_SIZE(lanes); i++) {
		if (lanes[i] >= ARRAY_SIZE(lanes) || used & BIT(lanes[i]))
			return false;
		used |= BIT(lanes[i]);
	}
	return !v4l2_fwnode_endpoint_parse(of_fwnode_handle(ep), cfg) &&
		cfg->bus_type == V4L2_MBUS_CSI2_CPHY && cfg->bus.mipi_csi2.num_data_lanes == 3;
}

static int check_endpoint(struct device_node *np, struct main_sensor *m)
{
	struct device_node *ep, *peer, *remote, *back;
	struct v4l2_fwnode_endpoint cfg = {}, sink = {};
	int ret = -EINVAL;

	if (of_graph_get_endpoint_count(np) != 1)
		return -EINVAL;
	ep = of_graph_get_next_endpoint(np, NULL);
	if (!ep)
		return -ENOLINK;
	remote = of_graph_get_remote_port_parent(ep);
	peer = of_graph_get_remote_endpoint(ep);
	back = peer ? of_graph_get_remote_endpoint(peer) : NULL;
	if (back == ep && node_is(remote, J10_SENINF) && of_device_is_available(remote) &&
	    valid_trios(ep, &cfg) && valid_trios(peer, &sink)) {
		m->bus.type = cfg.bus_type;
		m->bus.bus.mipi_csi2 = cfg.bus.mipi_csi2;
		ret = 0;
	}
	of_node_put(back);
	of_node_put(peer);
	of_node_put(remote);
	of_node_put(ep);
	return ret;
}

static int stream_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node, *eeprom;
	struct main_sensor *m;
	struct j10_cam *c;
	int i, ret;

	if (!of_device_is_compatible(of_root, "xiaomi,cezanne") ||
	    !of_device_is_compatible(of_root, "mediatek,mt6885") ||
	    !node_is(np, J10_CAM) || !string_is(np, "cam0_enable_sensor", "imx682sunny_mipi_raw"))
		return -ENODEV;
	eeprom = of_find_node_by_path("/i2c2@11D01000/camera_eeprom0@50");
	ret = eeprom && of_device_is_available(eeprom) &&
	      of_device_is_compatible(eeprom, "mediatek,camera_eeprom") &&
	      value_is(eeprom, "reg", 0x50) ? 0 : -ENODEV;
	of_node_put(eeprom);
	if (ret)
		return ret;
	m = devm_kzalloc(dev, sizeof(*m), GFP_KERNEL);
	if (!m)
		return -ENOMEM;
	c = &m->stream.cam;
	c->dev = dev;
	ret = check_endpoint(np, m) ?: claim_bus(c) ?: acquire_maps(c);
	for (i = 0; !ret && i < MAIN_RAILS; i++)
		ret = claim_supply(c, i);
	if (!ret)
		ret = claim_pins(c);
	if (ret)
		return dev_err_probe(dev, ret, "camera resources unavailable\n");
	m->wake = wakeup_source_register(dev, "j10-imx682-stream");
	if (!m->wake)
		return -ENOMEM;
	platform_set_drvdata(pdev, m);
	v4l2_subdev_init(&m->sd, &ops);
	m->sd.owner = THIS_MODULE;
	m->sd.dev = dev;
	m->sd.fwnode = dev_fwnode(dev);
	m->sd.internal_ops = &internal_ops;
	m->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	strscpy(m->sd.name, "imx682sunny 2-001a", sizeof(m->sd.name));
	m->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&m->sd.entity, 1, &m->pad);
	if (ret)
		goto release;
	ret = v4l2_subdev_init_finalize(&m->sd);
	if (ret)
		goto cleanup;
	ret = v4l2_async_register_subdev_sensor(&m->sd);
	if (!ret)
		return 0;
	v4l2_subdev_cleanup(&m->sd);
cleanup:
	media_entity_cleanup(&m->sd.entity);
release:
	wakeup_source_unregister(m->wake);
	return ret;
}

static void stream_remove(struct platform_device *pdev)
{
	struct main_sensor *m = platform_get_drvdata(pdev);

	v4l2_async_unregister_subdev(&m->sd);
	if (m->stream.live)
		disable(&m->sd, NULL, 0, 1);
	v4l2_subdev_cleanup(&m->sd);
	media_entity_cleanup(&m->sd.entity);
	wakeup_source_unregister(m->wake);
}

static const struct of_device_id match[] = {
	{ .compatible = "xiaomi,j10-imx682-stream" },
	{}
};
static struct platform_driver stream_driver = {
	.driver = { .name = "j10-imx682-stream", .of_match_table = match },
	.probe = stream_probe,
	.remove = stream_remove,
};
module_platform_driver(stream_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne IMX682 Sunny V4L2 C-PHY source");
