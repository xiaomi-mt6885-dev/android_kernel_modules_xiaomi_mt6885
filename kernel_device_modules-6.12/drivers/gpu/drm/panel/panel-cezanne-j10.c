/*
 * Copyright (c) 2015 MediaTek Inc.
 * Copyright (C) 2021 XiaoMi, Inc.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */
/* J10 60/120 Hz command mode. Keep LK rails enabled during bring-up. */
#include <linux/delay.h>
#include <linux/module.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <drm/drm_device.h>
#define CONFIG_MTK_PANEL_EXT
#include "../mediatek/mediatek_v2/mtk_drm_graphics_base.h"
#include "../mediatek/mediatek_v2/mtk_panel_ext.h"

struct lcm {
	struct drm_panel panel;
	struct device *dev;
	int error;
	bool awake;
	bool high_refresh;
};

#define lcm_dcs_write_seq_static(ctx, ...) do { \
	static const u8 data[] = { __VA_ARGS__ }; \
	lcm_dcs_write(ctx, data, sizeof(data)); \
} while (0)

static void lcm_dcs_write(struct lcm *ctx, const void *data, size_t len)
{
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	ssize_t ret;
	const u8 *addr;

	if (ctx->error < 0)
		return;

	addr = data;
	if ((int)*addr < 0xB0)
		ret = mipi_dsi_dcs_write_buffer(dsi, data, len);
	else
		ret = mipi_dsi_generic_write(dsi, data, len);
	if (ret < 0) {
		dev_err(ctx->dev, "error %zd writing seq: %ph\n", ret, data);
		ctx->error = ret;
	}
}

static int j10_prepare(struct drm_panel *panel)
{
	struct lcm *ctx = container_of(panel, struct lcm, panel);

	if (ctx->awake)
		return 0;
	ctx->error = 0;
	/*sleep out*/
	lcm_dcs_write_seq_static(ctx, 0x11);
	msleep(10);

	/* TE sync on*/
	lcm_dcs_write_seq_static(ctx, 0x35, 0x00);

	/*PPS Seting*/
	lcm_dcs_write_seq_static(ctx, 0x9D, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x9E, 0x11, 0x00, 0x00, 0x89, 0x30, 0x80, 0x09, 0x60,
										0x04, 0x38, 0x00, 0x08, 0x02, 0x1C, 0x02, 0x1C,
										0x02, 0x00, 0x02, 0x0E, 0x00, 0x20, 0x00, 0xBB,
										0x00, 0x07, 0x00, 0x0C, 0x0D, 0xB7, 0x0C, 0xB7,
										0x18, 0x00, 0x10, 0xF0, 0x03, 0x0C, 0x20, 0x00,
										0x06, 0x0B, 0x0B, 0x33, 0x0E, 0x1C, 0x2A, 0x38,
										0x46, 0x54, 0x62, 0x69, 0x70, 0x77, 0x79, 0x7B,
										0x7D, 0x7E, 0x01, 0x02, 0x01, 0x00, 0x09, 0x40,
										0x09, 0xBE, 0x19, 0xFC, 0x19, 0xFA, 0x19, 0xF8,
										0x1A, 0x38, 0x1A, 0x78, 0x1A, 0xB6, 0x2A, 0xF6,
										0x2B, 0x34, 0x2B, 0x74, 0x3B, 0x74, 0x6B, 0xF4,
										0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
										0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
										0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
										0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
										0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 );

	/* PAGE ADDRESS SET*/
	lcm_dcs_write_seq_static(ctx, 0x2A, 0x00,0x00,0x04,0x37);
	lcm_dcs_write_seq_static(ctx, 0x2B, 0x00,0x00,0x09,0x5F);

	/* 11bit dimming setting */
	lcm_dcs_write_seq_static(ctx, 0xF0, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x01);
	lcm_dcs_write_seq_static(ctx, 0xB7, 0x4F);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xA5, 0xA5);

	/* Err FG Set */
	lcm_dcs_write_seq_static(ctx, 0xF0, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x02);
	lcm_dcs_write_seq_static(ctx, 0xEC, 0x00,0xC2,0xC2,0x42);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x0D);
	lcm_dcs_write_seq_static(ctx, 0xEC, 0x19);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x06);
	lcm_dcs_write_seq_static(ctx, 0xE4, 0x10);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xA5, 0xA5);

	/* TE frequency change(to 121.4Hz/60.7hz) */
	lcm_dcs_write_seq_static(ctx, 0xF0, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0xFC, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x16);
	lcm_dcs_write_seq_static(ctx, 0xD1, 0x11);
	lcm_dcs_write_seq_static(ctx, 0xFC, 0xA5, 0xA5);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xA5, 0xA5);

	/* Ripple improvement setting */
	lcm_dcs_write_seq_static(ctx, 0xF0, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x36);
	lcm_dcs_write_seq_static(ctx, 0xD3, 0x0F);
	lcm_dcs_write_seq_static(ctx, 0xF7, 0x03);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xA5, 0xA5);

	/* OFC setting(MIPI 820Mbps OSC 91.8MHz) */
	lcm_dcs_write_seq_static(ctx, 0xF0, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0xFC, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x01);
	lcm_dcs_write_seq_static(ctx, 0xE4, 0xDF, 0x4C, 0xA2);
	lcm_dcs_write_seq_static(ctx, 0xE9, 0x11, 0x75, 0xDF, 0x4C, 0xA2, 0xA6, 0x37, 0xBE,
										 0xA6, 0x37, 0xBE, 0x00, 0x32, 0x32);
	lcm_dcs_write_seq_static(ctx, 0xFC, 0xA5, 0xA5);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xA5, 0xA5);
	msleep(80);

	/* Frequency Select */
	if (ctx->high_refresh)
		lcm_dcs_write_seq_static(ctx, 0x60, 0x10, 0x00);
	else
		lcm_dcs_write_seq_static(ctx, 0x60, 0x00, 0x00);
	/* Dimming Setting*/
	lcm_dcs_write_seq_static(ctx, 0xF0, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x06);
	lcm_dcs_write_seq_static(ctx, 0xB7, 0x10);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x05);
	lcm_dcs_write_seq_static(ctx, 0xB7, 0x13);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xA5, 0xA5);
	/* HBM Mode OFF(Normal Mode)*/
	lcm_dcs_write_seq_static(ctx, 0x53, 0x20, 0x00);
	/* Normal Mode Backlight Setting*/
	lcm_dcs_write_seq_static(ctx, 0x51, 0x00,0x00);

	/* ACL Mode(ACL OFF) */
	lcm_dcs_write_seq_static(ctx, 0xF0, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0x55, 0x00);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xA5, 0xA5);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0xD9);
	lcm_dcs_write_seq_static(ctx, 0xBB, 0x00);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xA5, 0xA5);

	/* CRC SRGB/P3 Setting */
	lcm_dcs_write_seq_static(ctx, 0x81, 0x92);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0x5A, 0x5A);
	lcm_dcs_write_seq_static(ctx, 0xB1, 0x00);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x01, 0xB1);
	lcm_dcs_write_seq_static(ctx, 0xB1, 0x9C, 0x07, 0x04, 0x3E, 0xC1, 0x13, 0x07, 0x07, 0xA5,
								  0x52, 0xE2, 0xD3, 0xB9, 0x11, 0xBD, 0xE4, 0xD8, 0x1B, 0xFF, 0xF5, 0xE0);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x2B, 0xB1);
	lcm_dcs_write_seq_static(ctx, 0xB1, 0xB7, 0x00, 0x00, 0x15, 0xC2, 0x00, 0x08, 0x08, 0xB9,
								  0x26, 0xEE, 0xDB, 0xDC, 0x05, 0xCC, 0xE4, 0xD7, 0x00, 0xFF, 0xFF, 0xFF);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xA5, 0xA5);

	 /*Display on*/
	lcm_dcs_write_seq_static(ctx, 0x29);

	ctx->awake = !ctx->error;
	return ctx->error;
}

static int j10_unprepare(struct drm_panel *panel)
{
	struct lcm *ctx = container_of(panel, struct lcm, panel);

	ctx->error = 0;
	lcm_dcs_write_seq_static(ctx, 0x28);
	msleep(20);
	lcm_dcs_write_seq_static(ctx, 0x10);
	msleep(120);
	ctx->awake = false;
	return ctx->error;
}


static const struct drm_display_mode default_mode = {
	/* 4.14 used an explicit vrefresh. Modern DRM calculates it from
	 * the totals. The DSI link remains at 820 Mbps in both modes.
	 */
	.clock = 1150 * 2430 * 60 / 1000,
	.hdisplay = 1080,
	.hsync_start = 1080 + 40,
	.hsync_end = 1080 + 40 + 10,
	.htotal = 1080 + 40 + 10 + 20,
	.vdisplay = 2400,
	.vsync_start = 2400 + 20,
	.vsync_end = 2400 + 20 + 2,
	.vtotal = 2400 + 20 + 2 + 8,
};

static struct mtk_panel_params ext_params = {
	.lcm_color_mode = MTK_DRM_COLOR_MODE_DISPLAY_P3,
	.physical_width_um = 69500,
	.physical_height_um = 154500,
	.output_mode = MTK_PANEL_DSC_SINGLE_PORT,
	.dsc_params = {
		.enable = 1,
		.ver = 17,
		.slice_mode = 1,
		.rgb_swap = 0,
		.dsc_cfg = 34,
		.rct_on = 1,
		.bit_per_channel = 8,
		.dsc_line_buf_depth = 9,
		.bp_enable = 1,
		.bit_per_pixel = 128,
		.pic_height = 2400,
		.pic_width = 1080,
		.slice_height = 8,
		.slice_width = 540,
		.chunk_size = 540,
		.xmit_delay = 512,
		.dec_delay = 526,
		.scale_value = 32,
		.increment_interval = 187,
		.decrement_interval = 7,
		.line_bpg_offset = 12,
		.nfl_bpg_offset = 3511,
		.slice_bpg_offset = 3255,
		.initial_offset = 6144,
		.final_offset = 4336,
		.flatness_minqp = 3,
		.flatness_maxqp = 12,
		.rc_model_size = 8192,
		.rc_edge_factor = 6,
		.rc_quant_incr_limit0 = 11,
		.rc_quant_incr_limit1 = 11,
		.rc_tgt_offset_hi = 3,
		.rc_tgt_offset_lo = 3,
		},
	.data_rate = 820,
};

static int j10_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct drm_display_mode *mode = drm_mode_duplicate(connector->dev, &default_mode);

	if (!mode)
		return -ENOMEM;
	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode);
	mode = drm_mode_duplicate(connector->dev, &default_mode);
	if (!mode)
		return 1;
	mode->clock *= 2;
	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER;
	drm_mode_probed_add(connector, mode);
	connector->display_info.width_mm = 69;
	connector->display_info.height_mm = 154;
	return 2;
}

static unsigned int last_brightness;
module_param(last_brightness, uint, 0444);

static int j10_brightness(void *dsi, dcs_write_gce cb, void *handle, unsigned int level)
{
	u8 cmd[] = { 0x51, 0, 0 };

	if (!cb)
		return -EINVAL;
	level = min(level, 2047U);
	cmd[1] = level >> 8;
	cmd[2] = level;
	cb(dsi, handle, cmd, sizeof(cmd));
	WRITE_ONCE(last_brightness, level);
	return 0;
}

/* Mode IDs are connector list indices. Do not assume mode 1 is fast. */
static int j10_refresh(struct drm_connector *conn, unsigned int index)
{
	struct drm_display_mode *mode;
	unsigned int i = 0;

	list_for_each_entry(mode, &conn->modes, head) {
		if (index == i++)
			return drm_mode_vrefresh(mode);
	}
	return -EINVAL;
}

static int j10_get_params(struct drm_panel *panel, struct drm_connector *conn,
			  struct mtk_panel_params **params, unsigned int index)
{
	if (index > 1)
		return -EINVAL;
	*params = &ext_params;
	return 0;
}

static int j10_set_params(struct drm_panel *panel, struct drm_connector *conn,
			  unsigned int index)
{
	/* Both J10 rates use identical DSC and lane parameters. */
	return index > 1 ? -EINVAL : 0;
}

static int j10_switch(struct drm_panel *panel, struct drm_connector *conn,
		      unsigned int from, unsigned int to,
		      enum MTK_PANEL_MODE_SWITCH_STAGE stage)
{
	struct lcm *ctx = container_of(panel, struct lcm, panel);
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	u8 cmd[] = { 0x60, 0x00, 0x00 };
	int hz;
	ssize_t ret;

	if (stage != AFTER_DSI_POWERON)
		return 0;
	hz = j10_refresh(conn, to);
	if (hz != 60 && hz != 120)
		return -EINVAL;
	cmd[1] = hz == 120 ? 0x10 : 0x00;
	ret = mipi_dsi_dcs_write_buffer(dsi, cmd, sizeof(cmd));
	if (ret < 0) {
		dev_err(ctx->dev, "J10 display: %d Hz switch failed: %zd\n", hz, ret);
		return ret;
	}
	ctx->high_refresh = hz == 120;
	dev_info_ratelimited(ctx->dev, "J10 display: selected %d Hz (%u -> %u)\n",
			     hz, from, to);
	return 0;
}

static struct mtk_panel_funcs ext_funcs = {
	.set_backlight_cmdq = j10_brightness,
	.ext_param_get = j10_get_params,
	.ext_param_set = j10_set_params,
	.mode_switch = j10_switch,
};
static const struct drm_panel_funcs panel_funcs = {
	.prepare = j10_prepare,
	.unprepare = j10_unprepare,
	.get_modes = j10_modes,
};

static int j10_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct lcm *ctx = devm_kzalloc(dev, sizeof(*ctx), GFP_KERNEL);
	int ret;

	if (!ctx)
		return -ENOMEM;
	ctx->dev = dev;
	ctx->awake = of_property_read_bool(dev->of_node, "xiaomi,lk-panel-on");
	mipi_dsi_set_drvdata(dsi, ctx);
	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_LPM | MIPI_DSI_CLOCK_NON_CONTINUOUS;
	drm_panel_init(&ctx->panel, dev, &panel_funcs, DRM_MODE_CONNECTOR_DSI);
	drm_panel_add(&ctx->panel);
	ret = mipi_dsi_attach(dsi);
	if (!ret) {
		ret = mtk_panel_ext_create(dev, &ext_params, &ext_funcs, &ctx->panel);
		if (!ret)
			return 0;
		mipi_dsi_detach(dsi);
	}
	drm_panel_remove(&ctx->panel);
	return ret;
}

static void j10_remove(struct mipi_dsi_device *dsi)
{
	struct lcm *ctx = mipi_dsi_get_drvdata(dsi);
	struct mtk_panel_ctx *ext = find_panel_ctx(&ctx->panel);

	if (ext) {
		mtk_panel_detach(ext);
		mtk_panel_remove(ext);
	}
	if (dsi->attached)
		mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);
}

static const struct of_device_id j10_match[] = {
	{ .compatible = "j10_38_08_0a_dsc_cmd,lcm" }, {}
};
MODULE_DEVICE_TABLE(of, j10_match);
static struct mipi_dsi_driver j10_driver = {
	.probe = j10_probe,
	.remove = j10_remove,
	.driver = { .name = "cezanne-j10", .of_match_table = j10_match },
};
module_mipi_dsi_driver(j10_driver);
MODULE_DESCRIPTION("Cezanne J10 DSC command mode panel");
MODULE_LICENSE("GPL");
