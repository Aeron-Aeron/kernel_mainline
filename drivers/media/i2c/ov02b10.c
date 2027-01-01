// SPDX-License-Identifier: GPL-2.0-only
/*
 * OmniVision OV02B10 camera sensor, 2 MP
 *
 * The register settings come from the vendor kernel of the Xiaomi ruby.
 *
 * Copyright (C) 2022 MediaTek Inc.
 * Copyright (C) 2027 Aeron
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <media/v4l2-cci.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-subdev.h>

/* The registers are in pages */
#define OV02B10_REG_PAGE		CCI_REG8(0xfd)
#define OV02B10_REG_COMMIT		CCI_REG8(0xfe)
#define   OV02B10_COMMIT		0x02
#define OV02B10_REG_SW_RESET		CCI_REG8(0xfc)

/* Page 0 */
#define OV02B10_REG_CHIP_ID		CCI_REG16(0x02)
#define OV02B10_CHIP_ID			0x002b

/* Page 1 */
#define OV02B10_REG_EXPOSURE		CCI_REG16(0x0e)
#define OV02B10_REG_VBLANK		CCI_REG16(0x14)
#define OV02B10_REG_ANALOG_GAIN		CCI_REG8(0x22)

/* Page 3 */
#define OV02B10_REG_STREAM		CCI_REG8(0xc2)

#define OV02B10_EXT_CLK			24000000
#define OV02B10_NUM_LANES		1
#define OV02B10_LINK_FREQ		330000000ULL
#define OV02B10_PIXEL_RATE		66000000ULL
#define OV02B10_CODE			MEDIA_BUS_FMT_SBGGR10_1X10

/* Lines without a picture that are always there, and the longest frame */
#define OV02B10_FLL_BASE		0x4c4
#define OV02B10_FLL_MAX			0x7ffe
#define OV02B10_EXPOSURE_MIN		4
#define OV02B10_EXPOSURE_MARGIN		7

/* In 1/16 */
#define OV02B10_GAIN_MIN		0x10
#define OV02B10_GAIN_MAX		0xf8

static const char * const ov02b10_supply_names[] = {
	"dovdd",	/* 1.8 V, I/O */
	"avdd",		/* 2.8 V, pixels */
};

struct ov02b10_mode {
	u32 width;
	u32 height;
	u32 llp;
	u32 fll;
	const struct cci_reg_sequence *regs;
	u32 num_regs;
};

struct ov02b10 {
	struct device *dev;
	struct regmap *regmap;
	struct clk *clk;
	struct gpio_desc *reset;
	struct regulator_bulk_data supplies[ARRAY_SIZE(ov02b10_supply_names)];

	struct v4l2_subdev sd;
	struct media_pad pad;

	struct v4l2_ctrl_handler ctrls;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *exposure;
};

static inline struct ov02b10 *to_ov02b10(struct v4l2_subdev *sd)
{
	return container_of_const(sd, struct ov02b10, sd);
}

static const struct cci_reg_sequence ov02b10_1600x1200_regs[] = {
	{ CCI_REG8(0xfd), 0x00 },
	{ CCI_REG8(0x24), 0x02 },
	{ CCI_REG8(0x25), 0x06 },
	{ CCI_REG8(0x29), 0x01 },
	{ CCI_REG8(0x2a), 0xb4 },
	{ CCI_REG8(0x2b), 0x00 },
	{ CCI_REG8(0x1e), 0x17 },
	{ CCI_REG8(0x33), 0x07 },
	{ CCI_REG8(0x35), 0x07 },
	{ CCI_REG8(0x4a), 0x0c },
	{ CCI_REG8(0x3a), 0x05 },
	{ CCI_REG8(0x3b), 0x02 },
	{ CCI_REG8(0x3e), 0x00 },
	{ CCI_REG8(0x46), 0x01 },
	{ CCI_REG8(0x6d), 0x03 },
	{ CCI_REG8(0xfd), 0x01 },
	{ CCI_REG8(0x0e), 0x02 },
	{ CCI_REG8(0x0f), 0x1a },
	{ CCI_REG8(0x18), 0x00 },
	{ CCI_REG8(0x22), 0xff },
	{ CCI_REG8(0x23), 0x02 },
	{ CCI_REG8(0x17), 0x2c },
	{ CCI_REG8(0x19), 0x20 },
	{ CCI_REG8(0x1b), 0x06 },
	{ CCI_REG8(0x1c), 0x04 },
	{ CCI_REG8(0x20), 0x03 },
	{ CCI_REG8(0x30), 0x01 },
	{ CCI_REG8(0x33), 0x01 },
	{ CCI_REG8(0x31), 0x0a },
	{ CCI_REG8(0x32), 0x09 },
	{ CCI_REG8(0x38), 0x01 },
	{ CCI_REG8(0x39), 0x01 },
	{ CCI_REG8(0x3a), 0x01 },
	{ CCI_REG8(0x3b), 0x01 },
	{ CCI_REG8(0x4f), 0x04 },
	{ CCI_REG8(0x4e), 0x05 },
	{ CCI_REG8(0x50), 0x01 },
	{ CCI_REG8(0x35), 0x0c },
	{ CCI_REG8(0x45), 0x2a },
	{ CCI_REG8(0x46), 0x2a },
	{ CCI_REG8(0x47), 0x2a },
	{ CCI_REG8(0x48), 0x2a },
	{ CCI_REG8(0x4a), 0x2c },
	{ CCI_REG8(0x4b), 0x2c },
	{ CCI_REG8(0x4c), 0x2c },
	{ CCI_REG8(0x4d), 0x2c },
	{ CCI_REG8(0x56), 0x3a },
	{ CCI_REG8(0x57), 0x0a },
	{ CCI_REG8(0x58), 0x24 },
	{ CCI_REG8(0x59), 0x20 },
	{ CCI_REG8(0x5a), 0x0a },
	{ CCI_REG8(0x5b), 0xff },
	{ CCI_REG8(0x37), 0x0a },
	{ CCI_REG8(0x42), 0x0e },
	{ CCI_REG8(0x68), 0x90 },
	{ CCI_REG8(0x69), 0xcd },
	{ CCI_REG8(0x6a), 0x8f },
	{ CCI_REG8(0x7c), 0x0a },
	{ CCI_REG8(0x7d), 0x09 },
	{ CCI_REG8(0x7e), 0x09 },
	{ CCI_REG8(0x7f), 0x08 },
	{ CCI_REG8(0x83), 0x14 },
	{ CCI_REG8(0x84), 0x14 },
	{ CCI_REG8(0x86), 0x14 },
	{ CCI_REG8(0x87), 0x07 },
	{ CCI_REG8(0x88), 0x0f },
	{ CCI_REG8(0x94), 0x02 },
	{ CCI_REG8(0x98), 0xd1 },
	{ CCI_REG8(0xfe), 0x02 },
	{ CCI_REG8(0xfd), 0x03 },
	{ CCI_REG8(0x97), 0x78 },
	{ CCI_REG8(0x98), 0x78 },
	{ CCI_REG8(0x99), 0x78 },
	{ CCI_REG8(0x9a), 0x78 },
	{ CCI_REG8(0xa1), 0x40 },
	{ CCI_REG8(0xb1), 0x30 },
	{ CCI_REG8(0xae), 0x0d },
	{ CCI_REG8(0x88), 0x5b },
	{ CCI_REG8(0x89), 0x7c },
	{ CCI_REG8(0xb4), 0x05 },
	{ CCI_REG8(0x8c), 0x40 },
	{ CCI_REG8(0x8e), 0x40 },
	{ CCI_REG8(0x90), 0x40 },
	{ CCI_REG8(0x92), 0x40 },
	{ CCI_REG8(0x9b), 0x46 },
	{ CCI_REG8(0xac), 0x40 },
	{ CCI_REG8(0xfd), 0x00 },
	{ CCI_REG8(0x5a), 0x15 },
	{ CCI_REG8(0x74), 0x01 },
	{ CCI_REG8(0xfd), 0x00 },
	{ CCI_REG8(0x50), 0x40 },
	{ CCI_REG8(0x52), 0xb0 },
	{ CCI_REG8(0xfd), 0x01 },
	{ CCI_REG8(0x03), 0x70 },
	{ CCI_REG8(0x05), 0x10 },
	{ CCI_REG8(0x07), 0x20 },
	{ CCI_REG8(0x09), 0xb0 },
	{ CCI_REG8(0xfb), 0x01 },
};

/* With 30 frames a second */
static const struct ov02b10_mode ov02b10_modes[] = {
	{
		.width = 1600,
		.height = 1200,
		.llp = 1792,
		.fll = 1221,
		.regs = ov02b10_1600x1200_regs,
		.num_regs = ARRAY_SIZE(ov02b10_1600x1200_regs),
	},
};

static const s64 ov02b10_link_freqs[] = {
	OV02B10_LINK_FREQ,
};

static const struct ov02b10_mode *ov02b10_find_mode(u32 width, u32 height)
{
	return v4l2_find_nearest_size(ov02b10_modes, ARRAY_SIZE(ov02b10_modes),
				      width, height, width, height);
}

static int ov02b10_write(struct ov02b10 *sensor, u32 reg, u32 val)
{
	int ret = 0;

	cci_write(sensor->regmap, OV02B10_REG_PAGE, 1, &ret);
	cci_write(sensor->regmap, reg, val, &ret);
	cci_write(sensor->regmap, OV02B10_REG_COMMIT, OV02B10_COMMIT, &ret);

	return ret;
}

static int ov02b10_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct ov02b10 *sensor = container_of_const(ctrl->handler, struct ov02b10, ctrls);
	const struct v4l2_mbus_framefmt *fmt;
	struct v4l2_subdev_state *state;
	int ret = 0;

	state = v4l2_subdev_get_locked_active_state(&sensor->sd);
	fmt = v4l2_subdev_state_get_format(state, 0);

	if (ctrl->id == V4L2_CID_VBLANK) {
		u32 max = fmt->height + ctrl->val - OV02B10_EXPOSURE_MARGIN;

		ret = __v4l2_ctrl_modify_range(sensor->exposure, OV02B10_EXPOSURE_MIN,
					       max, 1,
					       min_t(u32, max, sensor->exposure->default_value));
		if (ret)
			return ret;
	}

	if (!pm_runtime_get_if_in_use(sensor->dev))
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_VBLANK:
		ret = ov02b10_write(sensor, OV02B10_REG_VBLANK,
				    max(fmt->height + ctrl->val, OV02B10_FLL_BASE) -
				    OV02B10_FLL_BASE);
		break;
	case V4L2_CID_EXPOSURE:
		ret = ov02b10_write(sensor, OV02B10_REG_EXPOSURE, ctrl->val);
		break;
	case V4L2_CID_ANALOGUE_GAIN:
		ret = ov02b10_write(sensor, OV02B10_REG_ANALOG_GAIN, ctrl->val);
		break;
	default:
		ret = -EINVAL;
		break;
	}

	pm_runtime_put(sensor->dev);

	return ret;
}

static const struct v4l2_ctrl_ops ov02b10_ctrl_ops = {
	.s_ctrl = ov02b10_set_ctrl,
};

static int ov02b10_enum_mbus_code(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *state,
				  struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index)
		return -EINVAL;

	code->code = OV02B10_CODE;

	return 0;
}

static int ov02b10_enum_frame_size(struct v4l2_subdev *sd,
				   struct v4l2_subdev_state *state,
				   struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->index >= ARRAY_SIZE(ov02b10_modes))
		return -EINVAL;

	fse->min_width = ov02b10_modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = ov02b10_modes[fse->index].height;
	fse->max_height = fse->min_height;

	return 0;
}

static int ov02b10_set_fmt(struct v4l2_subdev *sd,
			   const struct v4l2_subdev_client_info *ci,
			   struct v4l2_subdev_state *state,
			   struct v4l2_subdev_format *fmt)
{
	struct ov02b10 *sensor = to_ov02b10(sd);
	const struct ov02b10_mode *mode;
	u32 vblank, hblank;
	int ret;

	mode = ov02b10_find_mode(fmt->format.width, fmt->format.height);

	fmt->format = (struct v4l2_mbus_framefmt) {
		.width = mode->width,
		.height = mode->height,
		.code = OV02B10_CODE,
		.field = V4L2_FIELD_NONE,
		.colorspace = V4L2_COLORSPACE_RAW,
		.ycbcr_enc = V4L2_YCBCR_ENC_601,
		.quantization = V4L2_QUANTIZATION_FULL_RANGE,
		.xfer_func = V4L2_XFER_FUNC_NONE,
	};

	if (fmt->which == V4L2_SUBDEV_FORMAT_ACTIVE &&
	    media_entity_is_streaming(&sd->entity))
		return -EBUSY;

	*v4l2_subdev_state_get_format(state, 0) = fmt->format;

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		return 0;

	hblank = mode->llp - mode->width;
	ret = __v4l2_ctrl_modify_range(sensor->hblank, hblank, hblank, 1, hblank);
	if (ret)
		return ret;

	vblank = mode->fll - mode->height;
	ret = __v4l2_ctrl_modify_range(sensor->vblank, vblank,
				       OV02B10_FLL_MAX - mode->height, 1, vblank);
	if (ret)
		return ret;

	return __v4l2_ctrl_s_ctrl(sensor->vblank, vblank);
}

static int ov02b10_enable_streams(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *state, u32 pad,
				  u64 streams_mask)
{
	const struct v4l2_mbus_framefmt *fmt = v4l2_subdev_state_get_format(state, 0);
	struct ov02b10 *sensor = to_ov02b10(sd);
	const struct ov02b10_mode *mode;
	int ret;

	ret = pm_runtime_resume_and_get(sensor->dev);
	if (ret)
		return ret;

	mode = ov02b10_find_mode(fmt->width, fmt->height);

	cci_write(sensor->regmap, OV02B10_REG_SW_RESET, 1, &ret);
	usleep_range(5000, 6000);
	cci_multi_reg_write(sensor->regmap, mode->regs, mode->num_regs, &ret);
	if (!ret)
		ret = __v4l2_ctrl_handler_setup(&sensor->ctrls);
	cci_write(sensor->regmap, OV02B10_REG_PAGE, 3, &ret);
	cci_write(sensor->regmap, OV02B10_REG_STREAM, 1, &ret);
	if (ret) {
		dev_err(sensor->dev, "cannot start: %d\n", ret);
		pm_runtime_put_autosuspend(sensor->dev);
	}

	return ret;
}

static int ov02b10_disable_streams(struct v4l2_subdev *sd,
				   struct v4l2_subdev_state *state, u32 pad,
				   u64 streams_mask)
{
	struct ov02b10 *sensor = to_ov02b10(sd);
	int ret = 0;

	cci_write(sensor->regmap, OV02B10_REG_PAGE, 3, &ret);
	cci_write(sensor->regmap, OV02B10_REG_STREAM, 0, &ret);
	if (ret)
		dev_err(sensor->dev, "cannot stop: %d\n", ret);

	pm_runtime_put_autosuspend(sensor->dev);

	return 0;
}

static int ov02b10_init_state(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *state)
{
	struct v4l2_subdev_format fmt = {
		.which = V4L2_SUBDEV_FORMAT_TRY,
		.format.width = ov02b10_modes[0].width,
		.format.height = ov02b10_modes[0].height,
	};

	return ov02b10_set_fmt(sd, NULL, state, &fmt);
}

static const struct v4l2_subdev_video_ops ov02b10_video_ops = {
	.s_stream = v4l2_subdev_s_stream_helper,
};

static const struct v4l2_subdev_pad_ops ov02b10_pad_ops = {
	.enum_mbus_code = ov02b10_enum_mbus_code,
	.enum_frame_size = ov02b10_enum_frame_size,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = ov02b10_set_fmt,
	.enable_streams = ov02b10_enable_streams,
	.disable_streams = ov02b10_disable_streams,
};

static const struct v4l2_subdev_ops ov02b10_subdev_ops = {
	.video = &ov02b10_video_ops,
	.pad = &ov02b10_pad_ops,
};

static const struct v4l2_subdev_internal_ops ov02b10_internal_ops = {
	.init_state = ov02b10_init_state,
};

static int ov02b10_power_on(struct device *dev)
{
	struct ov02b10 *sensor = to_ov02b10(dev_get_drvdata(dev));
	int ret;

	ret = regulator_bulk_enable(ARRAY_SIZE(sensor->supplies), sensor->supplies);
	if (ret)
		return ret;

	ret = clk_prepare_enable(sensor->clk);
	if (ret)
		goto err_supplies;

	usleep_range(1000, 1100);
	gpiod_set_value_cansleep(sensor->reset, 0);
	usleep_range(9000, 10000);

	return 0;

err_supplies:
	regulator_bulk_disable(ARRAY_SIZE(sensor->supplies), sensor->supplies);

	return ret;
}

static int ov02b10_power_off(struct device *dev)
{
	struct ov02b10 *sensor = to_ov02b10(dev_get_drvdata(dev));

	gpiod_set_value_cansleep(sensor->reset, 1);
	clk_disable_unprepare(sensor->clk);
	regulator_bulk_disable(ARRAY_SIZE(sensor->supplies), sensor->supplies);

	return 0;
}

static int ov02b10_identify(struct ov02b10 *sensor)
{
	u64 id;
	int ret = 0;

	cci_write(sensor->regmap, OV02B10_REG_PAGE, 0, &ret);
	cci_read(sensor->regmap, OV02B10_REG_CHIP_ID, &id, &ret);
	if (ret)
		return dev_err_probe(sensor->dev, ret, "no answer\n");

	if (id != OV02B10_CHIP_ID)
		return dev_err_probe(sensor->dev, -ENODEV, "unknown sensor: %#llx\n", id);

	return 0;
}

static int ov02b10_init_controls(struct ov02b10 *sensor)
{
	const struct ov02b10_mode *mode = &ov02b10_modes[0];
	struct v4l2_ctrl_handler *hdl = &sensor->ctrls;
	const struct v4l2_ctrl_ops *ops = &ov02b10_ctrl_ops;
	struct v4l2_fwnode_device_properties props;
	u32 hblank = mode->llp - mode->width;
	u32 vblank = mode->fll - mode->height;
	u32 max = mode->fll - OV02B10_EXPOSURE_MARGIN;
	struct v4l2_ctrl *link_freq;
	int ret;

	ret = v4l2_fwnode_device_parse(sensor->dev, &props);
	if (ret)
		return ret;

	v4l2_ctrl_handler_init(hdl, 8);

	link_freq = v4l2_ctrl_new_int_menu(hdl, ops, V4L2_CID_LINK_FREQ,
					   ARRAY_SIZE(ov02b10_link_freqs) - 1, 0,
					   ov02b10_link_freqs);
	if (link_freq)
		link_freq->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	v4l2_ctrl_new_std(hdl, ops, V4L2_CID_PIXEL_RATE, OV02B10_PIXEL_RATE,
			  OV02B10_PIXEL_RATE, 1, OV02B10_PIXEL_RATE);

	sensor->hblank = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_HBLANK, hblank,
					   hblank, 1, hblank);
	if (sensor->hblank)
		sensor->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	sensor->vblank = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_VBLANK, vblank,
					   OV02B10_FLL_MAX - mode->height, 1,
					   vblank);

	sensor->exposure = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_EXPOSURE,
					     OV02B10_EXPOSURE_MIN, max, 1, max);

	v4l2_ctrl_new_std(hdl, ops, V4L2_CID_ANALOGUE_GAIN, OV02B10_GAIN_MIN,
			  OV02B10_GAIN_MAX, 1, OV02B10_GAIN_MIN);

	v4l2_ctrl_new_fwnode_properties(hdl, ops, &props);

	if (hdl->error) {
		ret = hdl->error;
		v4l2_ctrl_handler_free(hdl);
		return ret;
	}

	sensor->sd.ctrl_handler = hdl;

	return 0;
}

static int ov02b10_check_endpoint(struct ov02b10 *sensor)
{
	struct v4l2_fwnode_endpoint cfg = { .bus_type = V4L2_MBUS_CSI2_DPHY };
	struct fwnode_handle *ep;
	unsigned long freqs;
	int ret;

	ep = fwnode_graph_get_endpoint_by_id(dev_fwnode(sensor->dev), 0, 0, 0);
	if (!ep)
		return dev_err_probe(sensor->dev, -EINVAL, "no endpoint\n");

	ret = v4l2_fwnode_endpoint_alloc_parse(ep, &cfg);
	fwnode_handle_put(ep);
	if (ret)
		return dev_err_probe(sensor->dev, ret, "cannot parse the endpoint\n");

	if (cfg.bus.mipi_csi2.num_data_lanes != OV02B10_NUM_LANES)
		ret = dev_err_probe(sensor->dev, -EINVAL, "wrong number of lanes\n");
	else
		ret = v4l2_link_freq_to_bitmap(sensor->dev, cfg.link_frequencies,
					       cfg.nr_of_link_frequencies,
					       ov02b10_link_freqs,
					       ARRAY_SIZE(ov02b10_link_freqs), &freqs);

	v4l2_fwnode_endpoint_free(&cfg);

	return ret;
}

static int ov02b10_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct ov02b10 *sensor;
	int i, ret;

	sensor = devm_kzalloc_obj(dev, *sensor);
	if (!sensor)
		return -ENOMEM;

	sensor->dev = dev;

	ret = ov02b10_check_endpoint(sensor);
	if (ret)
		return ret;

	sensor->regmap = devm_cci_regmap_init_i2c(client, 8);
	if (IS_ERR(sensor->regmap))
		return dev_err_probe(dev, PTR_ERR(sensor->regmap), "no regmap\n");

	sensor->clk = devm_v4l2_sensor_clk_get(dev, NULL);
	if (IS_ERR(sensor->clk))
		return dev_err_probe(dev, PTR_ERR(sensor->clk), "no clock\n");

	if (clk_get_rate(sensor->clk) != OV02B10_EXT_CLK)
		return dev_err_probe(dev, -EINVAL, "clock with %lu Hz is not supported\n",
				     clk_get_rate(sensor->clk));

	for (i = 0; i < ARRAY_SIZE(ov02b10_supply_names); i++)
		sensor->supplies[i].supply = ov02b10_supply_names[i];
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(sensor->supplies), sensor->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "no supplies\n");

	sensor->reset = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(sensor->reset))
		return dev_err_probe(dev, PTR_ERR(sensor->reset), "no reset line\n");

	v4l2_i2c_subdev_init(&sensor->sd, client, &ov02b10_subdev_ops);

	ret = ov02b10_power_on(dev);
	if (ret)
		return dev_err_probe(dev, ret, "cannot power on\n");

	ret = ov02b10_identify(sensor);
	if (ret)
		goto err_power_off;

	ret = ov02b10_init_controls(sensor);
	if (ret) {
		dev_err_probe(dev, ret, "no controls\n");
		goto err_power_off;
	}

	sensor->sd.internal_ops = &ov02b10_internal_ops;
	sensor->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	sensor->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	sensor->sd.state_lock = sensor->ctrls.lock;
	sensor->pad.flags = MEDIA_PAD_FL_SOURCE;

	ret = media_entity_pads_init(&sensor->sd.entity, 1, &sensor->pad);
	if (ret)
		goto err_ctrls;

	ret = v4l2_subdev_init_finalize(&sensor->sd);
	if (ret)
		goto err_entity;

	pm_runtime_set_active(dev);
	pm_runtime_get_noresume(dev);
	pm_runtime_enable(dev);
	pm_runtime_set_autosuspend_delay(dev, 1000);
	pm_runtime_use_autosuspend(dev);

	ret = v4l2_async_register_subdev_sensor(&sensor->sd);
	if (ret) {
		dev_err_probe(dev, ret, "cannot register\n");
		goto err_pm;
	}

	pm_runtime_put_autosuspend(dev);

	return 0;

err_pm:
	pm_runtime_dont_use_autosuspend(dev);
	pm_runtime_disable(dev);
	pm_runtime_set_suspended(dev);
	pm_runtime_put_noidle(dev);
	v4l2_subdev_cleanup(&sensor->sd);
err_entity:
	media_entity_cleanup(&sensor->sd.entity);
err_ctrls:
	v4l2_ctrl_handler_free(&sensor->ctrls);
err_power_off:
	ov02b10_power_off(dev);

	return ret;
}

static void ov02b10_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct ov02b10 *sensor = to_ov02b10(sd);

	v4l2_async_unregister_subdev(sd);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(&sensor->ctrls);

	pm_runtime_dont_use_autosuspend(&client->dev);
	pm_runtime_disable(&client->dev);
	if (!pm_runtime_status_suspended(&client->dev)) {
		ov02b10_power_off(&client->dev);
		pm_runtime_set_suspended(&client->dev);
	}
}

static DEFINE_RUNTIME_DEV_PM_OPS(ov02b10_pm_ops, ov02b10_power_off,
				 ov02b10_power_on, NULL);

static const struct of_device_id ov02b10_of_match[] = {
	{ .compatible = "ovti,ov02b10" },
	{ }
};
MODULE_DEVICE_TABLE(of, ov02b10_of_match);

static struct i2c_driver ov02b10_driver = {
	.driver = {
		.name = "ov02b10",
		.of_match_table = ov02b10_of_match,
		.pm = pm_ptr(&ov02b10_pm_ops),
	},
	.probe = ov02b10_probe,
	.remove = ov02b10_remove,
};
module_i2c_driver(ov02b10_driver);

MODULE_DESCRIPTION("OmniVision OV02B10 sensor driver");
MODULE_LICENSE("GPL");
