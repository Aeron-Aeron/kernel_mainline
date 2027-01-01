// SPDX-License-Identifier: GPL-2.0-only
/*
 * Samsung S5K4H7 camera sensor, 8 MP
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
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <media/v4l2-cci.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-subdev.h>

#define S5K4H7_REG_CHIP_ID		CCI_REG16(0x0000)
#define S5K4H7_CHIP_ID			0x487b
#define S5K4H7_REG_FRAME_COUNT		CCI_REG8(0x0005)
#define S5K4H7_FRAME_COUNT_IDLE		0xff
#define S5K4H7_REG_MODE_SELECT		CCI_REG8(0x0100)
#define S5K4H7_REG_EXPOSURE		CCI_REG16(0x0202)
#define S5K4H7_REG_ANALOG_GAIN		CCI_REG16(0x0204)
#define S5K4H7_REG_FLL			CCI_REG16(0x0340)

#define S5K4H7_EXT_CLK			24000000
#define S5K4H7_NUM_LANES		4
#define S5K4H7_LINK_FREQ		336000000ULL
#define S5K4H7_PIXEL_RATE		280000000ULL
#define S5K4H7_CODE			MEDIA_BUS_FMT_SGRBG10_1X10

#define S5K4H7_FLL_MAX			0xfffa
#define S5K4H7_EXPOSURE_MIN		5
#define S5K4H7_EXPOSURE_MARGIN		5

/* In 1/32 */
#define S5K4H7_GAIN_MIN			0x20
#define S5K4H7_GAIN_MAX			0x200

static const char * const s5k4h7_supply_names[] = {
	"avdd",		/* 2.8 V, pixels */
	"dvdd",		/* 1.2 V, core */
	"dovdd",	/* 1.8 V, I/O */
};

struct s5k4h7_mode {
	u32 width;
	u32 height;
	u32 llp;
	u32 fll;
	const struct cci_reg_sequence *regs;
	u32 num_regs;
};

struct s5k4h7 {
	struct device *dev;
	struct regmap *regmap;
	struct clk *clk;
	struct gpio_desc *reset;
	struct gpio_desc *powerdown;
	struct regulator_bulk_data supplies[ARRAY_SIZE(s5k4h7_supply_names)];

	struct v4l2_subdev sd;
	struct media_pad pad;

	struct v4l2_ctrl_handler ctrls;
	struct v4l2_ctrl *vblank;
	struct v4l2_ctrl *hblank;
	struct v4l2_ctrl *exposure;
};

static inline struct s5k4h7 *to_s5k4h7(struct v4l2_subdev *sd)
{
	return container_of_const(sd, struct s5k4h7, sd);
}

static const struct cci_reg_sequence s5k4h7_init_regs[] = {
	{ CCI_REG8(0x0100), 0x00 },
	{ CCI_REG8(0x0000), 0x12 },
	{ CCI_REG8(0x0000), 0x48 },
	{ CCI_REG8(0x0a02), 0x15 },
	{ CCI_REG8(0x0100), 0x00 },
	{ CCI_REG8(0x0b05), 0x01 },
	{ CCI_REG8(0x3074), 0x06 },
	{ CCI_REG8(0x3075), 0x2f },
	{ CCI_REG8(0x308a), 0x20 },
	{ CCI_REG8(0x308b), 0x08 },
	{ CCI_REG8(0x308c), 0x0b },
	{ CCI_REG8(0x3081), 0x07 },
	{ CCI_REG8(0x307b), 0x85 },
	{ CCI_REG8(0x307a), 0x0a },
	{ CCI_REG8(0x3079), 0x0a },
	{ CCI_REG8(0x306e), 0x71 },
	{ CCI_REG8(0x306f), 0x28 },
	{ CCI_REG8(0x301f), 0x20 },
	{ CCI_REG8(0x306b), 0x9a },
	{ CCI_REG8(0x3091), 0x1f },
	{ CCI_REG8(0x30c4), 0x06 },
	{ CCI_REG8(0x3200), 0x09 },
	{ CCI_REG8(0x306a), 0x79 },
	{ CCI_REG8(0x30b0), 0xff },
	{ CCI_REG8(0x306d), 0x08 },
	{ CCI_REG8(0x3080), 0x00 },
	{ CCI_REG8(0x3929), 0x3f },
	{ CCI_REG8(0x3084), 0x16 },
	{ CCI_REG8(0x3070), 0x0f },
	{ CCI_REG8(0x3b45), 0x01 },
	{ CCI_REG8(0x30c2), 0x05 },
	{ CCI_REG8(0x3069), 0x87 },
	{ CCI_REG8(0x3924), 0x7f },
	{ CCI_REG8(0x3925), 0xfd },
	{ CCI_REG8(0x3c08), 0xff },
	{ CCI_REG8(0x3c09), 0xff },
	{ CCI_REG8(0x3c31), 0xff },
	{ CCI_REG8(0x3c32), 0xff },
	{ CCI_REG8(0x3931), 0x02 },
};

static const struct cci_reg_sequence s5k4h7_3264x2448_regs[] = {
	{ CCI_REG8(0x0100), 0x00 },
	{ CCI_REG8(0x0136), 0x18 },
	{ CCI_REG8(0x0137), 0x00 },
	{ CCI_REG8(0x0305), 0x06 },
	{ CCI_REG8(0x0306), 0x00 },
	{ CCI_REG8(0x0307), 0x8c },
	{ CCI_REG8(0x030d), 0x06 },
	{ CCI_REG8(0x030e), 0x00 },
	{ CCI_REG8(0x030f), 0xa8 },
	{ CCI_REG8(0x3c1f), 0x00 },
	{ CCI_REG8(0x3c17), 0x00 },
	{ CCI_REG8(0x3c1c), 0x05 },
	{ CCI_REG8(0x3c1d), 0x15 },
	{ CCI_REG8(0x0301), 0x04 },
	{ CCI_REG8(0x0820), 0x02 },
	{ CCI_REG8(0x0821), 0xa0 },
	{ CCI_REG8(0x0822), 0x00 },
	{ CCI_REG8(0x0823), 0x00 },
	{ CCI_REG8(0x0112), 0x0a },
	{ CCI_REG8(0x0113), 0x0a },
	{ CCI_REG8(0x0114), 0x03 },
	{ CCI_REG8(0x3906), 0x04 },
	{ CCI_REG8(0x0344), 0x00 },
	{ CCI_REG8(0x0345), 0x08 },
	{ CCI_REG8(0x0346), 0x00 },
	{ CCI_REG8(0x0347), 0x08 },
	{ CCI_REG8(0x0348), 0x0c },
	{ CCI_REG8(0x0349), 0xc7 },
	{ CCI_REG8(0x034a), 0x09 },
	{ CCI_REG8(0x034b), 0x97 },
	{ CCI_REG8(0x034c), 0x0c },
	{ CCI_REG8(0x034d), 0xc0 },
	{ CCI_REG8(0x034e), 0x09 },
	{ CCI_REG8(0x034f), 0x90 },
	{ CCI_REG8(0x0900), 0x00 },
	{ CCI_REG8(0x0901), 0x00 },
	{ CCI_REG8(0x0381), 0x01 },
	{ CCI_REG8(0x0383), 0x01 },
	{ CCI_REG8(0x0385), 0x01 },
	{ CCI_REG8(0x0387), 0x01 },
	{ CCI_REG8(0x0101), 0x00 },
	{ CCI_REG8(0x0340), 0x09 },
	{ CCI_REG8(0x0341), 0xe2 },
	{ CCI_REG8(0x0342), 0x0e },
	{ CCI_REG8(0x0343), 0x68 },
	{ CCI_REG8(0x0200), 0x0d },
	{ CCI_REG8(0x0201), 0xd8 },
	{ CCI_REG8(0x0202), 0x00 },
	{ CCI_REG8(0x0203), 0x02 },
	{ CCI_REG8(0x3400), 0x01 },
};

static const struct cci_reg_sequence s5k4h7_1632x1224_regs[] = {
	{ CCI_REG8(0x0100), 0x00 },
	{ CCI_REG8(0x0136), 0x18 },
	{ CCI_REG8(0x0137), 0x00 },
	{ CCI_REG8(0x0305), 0x06 },
	{ CCI_REG8(0x0306), 0x00 },
	{ CCI_REG8(0x0307), 0x8c },
	{ CCI_REG8(0x030d), 0x06 },
	{ CCI_REG8(0x030e), 0x00 },
	{ CCI_REG8(0x030f), 0xa8 },
	{ CCI_REG8(0x3c1f), 0x00 },
	{ CCI_REG8(0x3c17), 0x00 },
	{ CCI_REG8(0x3c1c), 0x05 },
	{ CCI_REG8(0x3c1d), 0x15 },
	{ CCI_REG8(0x0301), 0x04 },
	{ CCI_REG8(0x0820), 0x02 },
	{ CCI_REG8(0x0821), 0xa0 },
	{ CCI_REG8(0x0822), 0x00 },
	{ CCI_REG8(0x0823), 0x00 },
	{ CCI_REG8(0x0112), 0x0a },
	{ CCI_REG8(0x0113), 0x0a },
	{ CCI_REG8(0x0114), 0x03 },
	{ CCI_REG8(0x3906), 0x00 },
	{ CCI_REG8(0x0344), 0x00 },
	{ CCI_REG8(0x0345), 0x08 },
	{ CCI_REG8(0x0346), 0x00 },
	{ CCI_REG8(0x0347), 0x08 },
	{ CCI_REG8(0x0348), 0x0c },
	{ CCI_REG8(0x0349), 0xc7 },
	{ CCI_REG8(0x034a), 0x09 },
	{ CCI_REG8(0x034b), 0x97 },
	{ CCI_REG8(0x034c), 0x06 },
	{ CCI_REG8(0x034d), 0x60 },
	{ CCI_REG8(0x034e), 0x04 },
	{ CCI_REG8(0x034f), 0xc8 },
	{ CCI_REG8(0x0900), 0x01 },
	{ CCI_REG8(0x0901), 0x22 },
	{ CCI_REG8(0x0381), 0x01 },
	{ CCI_REG8(0x0383), 0x01 },
	{ CCI_REG8(0x0385), 0x01 },
	{ CCI_REG8(0x0387), 0x03 },
	{ CCI_REG8(0x0101), 0x00 },
	{ CCI_REG8(0x0340), 0x0c },
	{ CCI_REG8(0x0341), 0x50 },
	{ CCI_REG8(0x0342), 0x0e },
	{ CCI_REG8(0x0343), 0x68 },
	{ CCI_REG8(0x0200), 0x0d },
	{ CCI_REG8(0x0201), 0xd8 },
	{ CCI_REG8(0x0202), 0x00 },
	{ CCI_REG8(0x0203), 0x02 },
	{ CCI_REG8(0x3400), 0x01 },
};

/* Both with 30 frames a second */
static const struct s5k4h7_mode s5k4h7_modes[] = {
	{
		.width = 3264,
		.height = 2448,
		.llp = 3688,
		.fll = 2530,
		.regs = s5k4h7_3264x2448_regs,
		.num_regs = ARRAY_SIZE(s5k4h7_3264x2448_regs),
	},
	{
		.width = 1632,
		.height = 1224,
		.llp = 3688,
		.fll = 2530,
		.regs = s5k4h7_1632x1224_regs,
		.num_regs = ARRAY_SIZE(s5k4h7_1632x1224_regs),
	},
};

static const s64 s5k4h7_link_freqs[] = {
	S5K4H7_LINK_FREQ,
};

static const struct s5k4h7_mode *s5k4h7_find_mode(u32 width, u32 height)
{
	return v4l2_find_nearest_size(s5k4h7_modes, ARRAY_SIZE(s5k4h7_modes),
				      width, height, width, height);
}

static int s5k4h7_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct s5k4h7 *sensor = container_of_const(ctrl->handler, struct s5k4h7, ctrls);
	const struct v4l2_mbus_framefmt *fmt;
	struct v4l2_subdev_state *state;
	int ret = 0;

	state = v4l2_subdev_get_locked_active_state(&sensor->sd);
	fmt = v4l2_subdev_state_get_format(state, 0);

	if (ctrl->id == V4L2_CID_VBLANK) {
		u32 max = fmt->height + ctrl->val - S5K4H7_EXPOSURE_MARGIN;

		ret = __v4l2_ctrl_modify_range(sensor->exposure, S5K4H7_EXPOSURE_MIN,
					       max, 1,
					       min_t(u32, max, sensor->exposure->default_value));
		if (ret)
			return ret;
	}

	if (!pm_runtime_get_if_in_use(sensor->dev))
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_VBLANK:
		cci_write(sensor->regmap, S5K4H7_REG_FLL, fmt->height + ctrl->val, &ret);
		break;
	case V4L2_CID_EXPOSURE:
		cci_write(sensor->regmap, S5K4H7_REG_EXPOSURE, ctrl->val, &ret);
		break;
	case V4L2_CID_ANALOGUE_GAIN:
		cci_write(sensor->regmap, S5K4H7_REG_ANALOG_GAIN, ctrl->val, &ret);
		break;
	default:
		ret = -EINVAL;
		break;
	}

	pm_runtime_put(sensor->dev);

	return ret;
}

static const struct v4l2_ctrl_ops s5k4h7_ctrl_ops = {
	.s_ctrl = s5k4h7_set_ctrl,
};

static int s5k4h7_enum_mbus_code(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state,
				 struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index)
		return -EINVAL;

	code->code = S5K4H7_CODE;

	return 0;
}

static int s5k4h7_enum_frame_size(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *state,
				  struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->index >= ARRAY_SIZE(s5k4h7_modes))
		return -EINVAL;

	fse->min_width = s5k4h7_modes[fse->index].width;
	fse->max_width = fse->min_width;
	fse->min_height = s5k4h7_modes[fse->index].height;
	fse->max_height = fse->min_height;

	return 0;
}

static int s5k4h7_set_fmt(struct v4l2_subdev *sd,
			  const struct v4l2_subdev_client_info *ci,
			  struct v4l2_subdev_state *state,
			  struct v4l2_subdev_format *fmt)
{
	struct s5k4h7 *sensor = to_s5k4h7(sd);
	const struct s5k4h7_mode *mode;
	u32 vblank, hblank;
	int ret;

	mode = s5k4h7_find_mode(fmt->format.width, fmt->format.height);

	fmt->format = (struct v4l2_mbus_framefmt) {
		.width = mode->width,
		.height = mode->height,
		.code = S5K4H7_CODE,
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
				       S5K4H7_FLL_MAX - mode->height, 1, vblank);
	if (ret)
		return ret;

	return __v4l2_ctrl_s_ctrl(sensor->vblank, vblank);
}

static int s5k4h7_enable_streams(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state, u32 pad,
				 u64 streams_mask)
{
	const struct v4l2_mbus_framefmt *fmt = v4l2_subdev_state_get_format(state, 0);
	struct s5k4h7 *sensor = to_s5k4h7(sd);
	const struct s5k4h7_mode *mode;
	int ret;

	ret = pm_runtime_resume_and_get(sensor->dev);
	if (ret)
		return ret;

	mode = s5k4h7_find_mode(fmt->width, fmt->height);

	cci_multi_reg_write(sensor->regmap, s5k4h7_init_regs,
			    ARRAY_SIZE(s5k4h7_init_regs), &ret);
	cci_multi_reg_write(sensor->regmap, mode->regs, mode->num_regs, &ret);
	if (!ret)
		ret = __v4l2_ctrl_handler_setup(&sensor->ctrls);
	cci_write(sensor->regmap, S5K4H7_REG_MODE_SELECT, 1, &ret);
	if (ret) {
		dev_err(sensor->dev, "cannot start: %d\n", ret);
		pm_runtime_put_autosuspend(sensor->dev);
	}

	return ret;
}

static int s5k4h7_disable_streams(struct v4l2_subdev *sd,
				  struct v4l2_subdev_state *state, u32 pad,
				  u64 streams_mask)
{
	struct s5k4h7 *sensor = to_s5k4h7(sd);
	int err, ret = 0;
	u64 count;

	cci_write(sensor->regmap, S5K4H7_REG_MODE_SELECT, 0, &ret);

	/* It finishes the picture first */
	if (!ret)
		ret = read_poll_timeout(cci_read, err, err || count == S5K4H7_FRAME_COUNT_IDLE,
					1000, 100000, true, sensor->regmap,
					S5K4H7_REG_FRAME_COUNT, &count, NULL);
	if (ret)
		dev_err(sensor->dev, "cannot stop: %d\n", ret);

	pm_runtime_put_autosuspend(sensor->dev);

	return 0;
}

static int s5k4h7_init_state(struct v4l2_subdev *sd,
			     struct v4l2_subdev_state *state)
{
	struct v4l2_subdev_format fmt = {
		.which = V4L2_SUBDEV_FORMAT_TRY,
		.format.width = s5k4h7_modes[0].width,
		.format.height = s5k4h7_modes[0].height,
	};

	return s5k4h7_set_fmt(sd, NULL, state, &fmt);
}

static const struct v4l2_subdev_video_ops s5k4h7_video_ops = {
	.s_stream = v4l2_subdev_s_stream_helper,
};

static const struct v4l2_subdev_pad_ops s5k4h7_pad_ops = {
	.enum_mbus_code = s5k4h7_enum_mbus_code,
	.enum_frame_size = s5k4h7_enum_frame_size,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = s5k4h7_set_fmt,
	.enable_streams = s5k4h7_enable_streams,
	.disable_streams = s5k4h7_disable_streams,
};

static const struct v4l2_subdev_ops s5k4h7_subdev_ops = {
	.video = &s5k4h7_video_ops,
	.pad = &s5k4h7_pad_ops,
};

static const struct v4l2_subdev_internal_ops s5k4h7_internal_ops = {
	.init_state = s5k4h7_init_state,
};

static int s5k4h7_power_on(struct device *dev)
{
	struct s5k4h7 *sensor = to_s5k4h7(dev_get_drvdata(dev));
	int ret;

	ret = regulator_bulk_enable(ARRAY_SIZE(sensor->supplies), sensor->supplies);
	if (ret)
		return ret;

	gpiod_set_value_cansleep(sensor->powerdown, 0);
	ret = clk_prepare_enable(sensor->clk);
	if (ret)
		goto err_supplies;

	usleep_range(1000, 1100);
	gpiod_set_value_cansleep(sensor->reset, 0);
	usleep_range(2000, 3000);

	return 0;

err_supplies:
	gpiod_set_value_cansleep(sensor->powerdown, 1);
	regulator_bulk_disable(ARRAY_SIZE(sensor->supplies), sensor->supplies);

	return ret;
}

static int s5k4h7_power_off(struct device *dev)
{
	struct s5k4h7 *sensor = to_s5k4h7(dev_get_drvdata(dev));

	gpiod_set_value_cansleep(sensor->reset, 1);
	clk_disable_unprepare(sensor->clk);
	gpiod_set_value_cansleep(sensor->powerdown, 1);
	regulator_bulk_disable(ARRAY_SIZE(sensor->supplies), sensor->supplies);

	return 0;
}

static int s5k4h7_identify(struct s5k4h7 *sensor)
{
	u64 id;
	int ret = 0;

	cci_read(sensor->regmap, S5K4H7_REG_CHIP_ID, &id, &ret);
	if (ret)
		return dev_err_probe(sensor->dev, ret, "no answer\n");

	if (id != S5K4H7_CHIP_ID)
		return dev_err_probe(sensor->dev, -ENODEV, "unknown sensor: %#llx\n", id);

	return 0;
}

static int s5k4h7_init_controls(struct s5k4h7 *sensor)
{
	const struct s5k4h7_mode *mode = &s5k4h7_modes[0];
	struct v4l2_ctrl_handler *hdl = &sensor->ctrls;
	const struct v4l2_ctrl_ops *ops = &s5k4h7_ctrl_ops;
	struct v4l2_fwnode_device_properties props;
	u32 hblank = mode->llp - mode->width;
	u32 vblank = mode->fll - mode->height;
	u32 max = mode->fll - S5K4H7_EXPOSURE_MARGIN;
	struct v4l2_ctrl *link_freq;
	int ret;

	ret = v4l2_fwnode_device_parse(sensor->dev, &props);
	if (ret)
		return ret;

	v4l2_ctrl_handler_init(hdl, 8);

	link_freq = v4l2_ctrl_new_int_menu(hdl, ops, V4L2_CID_LINK_FREQ,
					   ARRAY_SIZE(s5k4h7_link_freqs) - 1, 0,
					   s5k4h7_link_freqs);
	if (link_freq)
		link_freq->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	v4l2_ctrl_new_std(hdl, ops, V4L2_CID_PIXEL_RATE, S5K4H7_PIXEL_RATE,
			  S5K4H7_PIXEL_RATE, 1, S5K4H7_PIXEL_RATE);

	sensor->hblank = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_HBLANK, hblank,
					   hblank, 1, hblank);
	if (sensor->hblank)
		sensor->hblank->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	sensor->vblank = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_VBLANK, vblank,
					   S5K4H7_FLL_MAX - mode->height, 1,
					   vblank);

	sensor->exposure = v4l2_ctrl_new_std(hdl, ops, V4L2_CID_EXPOSURE,
					     S5K4H7_EXPOSURE_MIN, max, 1, max);

	v4l2_ctrl_new_std(hdl, ops, V4L2_CID_ANALOGUE_GAIN, S5K4H7_GAIN_MIN,
			  S5K4H7_GAIN_MAX, 1, S5K4H7_GAIN_MIN);

	v4l2_ctrl_new_fwnode_properties(hdl, ops, &props);

	if (hdl->error) {
		ret = hdl->error;
		v4l2_ctrl_handler_free(hdl);
		return ret;
	}

	sensor->sd.ctrl_handler = hdl;

	return 0;
}

static int s5k4h7_check_endpoint(struct s5k4h7 *sensor)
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

	if (cfg.bus.mipi_csi2.num_data_lanes != S5K4H7_NUM_LANES)
		ret = dev_err_probe(sensor->dev, -EINVAL, "wrong number of lanes\n");
	else
		ret = v4l2_link_freq_to_bitmap(sensor->dev, cfg.link_frequencies,
					       cfg.nr_of_link_frequencies,
					       s5k4h7_link_freqs,
					       ARRAY_SIZE(s5k4h7_link_freqs), &freqs);

	v4l2_fwnode_endpoint_free(&cfg);

	return ret;
}

static int s5k4h7_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct s5k4h7 *sensor;
	int i, ret;

	sensor = devm_kzalloc_obj(dev, *sensor);
	if (!sensor)
		return -ENOMEM;

	sensor->dev = dev;

	ret = s5k4h7_check_endpoint(sensor);
	if (ret)
		return ret;

	sensor->regmap = devm_cci_regmap_init_i2c(client, 16);
	if (IS_ERR(sensor->regmap))
		return dev_err_probe(dev, PTR_ERR(sensor->regmap), "no regmap\n");

	sensor->clk = devm_v4l2_sensor_clk_get(dev, NULL);
	if (IS_ERR(sensor->clk))
		return dev_err_probe(dev, PTR_ERR(sensor->clk), "no clock\n");

	if (clk_get_rate(sensor->clk) != S5K4H7_EXT_CLK)
		return dev_err_probe(dev, -EINVAL, "clock with %lu Hz is not supported\n",
				     clk_get_rate(sensor->clk));

	for (i = 0; i < ARRAY_SIZE(s5k4h7_supply_names); i++)
		sensor->supplies[i].supply = s5k4h7_supply_names[i];
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(sensor->supplies), sensor->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "no supplies\n");

	sensor->reset = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(sensor->reset))
		return dev_err_probe(dev, PTR_ERR(sensor->reset), "no reset line\n");

	sensor->powerdown = devm_gpiod_get_optional(dev, "powerdown", GPIOD_OUT_HIGH);
	if (IS_ERR(sensor->powerdown))
		return dev_err_probe(dev, PTR_ERR(sensor->powerdown), "no powerdown line\n");

	v4l2_i2c_subdev_init(&sensor->sd, client, &s5k4h7_subdev_ops);

	ret = s5k4h7_power_on(dev);
	if (ret)
		return dev_err_probe(dev, ret, "cannot power on\n");

	ret = s5k4h7_identify(sensor);
	if (ret)
		goto err_power_off;

	ret = s5k4h7_init_controls(sensor);
	if (ret) {
		dev_err_probe(dev, ret, "no controls\n");
		goto err_power_off;
	}

	sensor->sd.internal_ops = &s5k4h7_internal_ops;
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
	s5k4h7_power_off(dev);

	return ret;
}

static void s5k4h7_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct s5k4h7 *sensor = to_s5k4h7(sd);

	v4l2_async_unregister_subdev(sd);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(&sensor->ctrls);

	pm_runtime_dont_use_autosuspend(&client->dev);
	pm_runtime_disable(&client->dev);
	if (!pm_runtime_status_suspended(&client->dev)) {
		s5k4h7_power_off(&client->dev);
		pm_runtime_set_suspended(&client->dev);
	}
}

static DEFINE_RUNTIME_DEV_PM_OPS(s5k4h7_pm_ops, s5k4h7_power_off,
				 s5k4h7_power_on, NULL);

static const struct of_device_id s5k4h7_of_match[] = {
	{ .compatible = "samsung,s5k4h7" },
	{ }
};
MODULE_DEVICE_TABLE(of, s5k4h7_of_match);

static struct i2c_driver s5k4h7_driver = {
	.driver = {
		.name = "s5k4h7",
		.of_match_table = s5k4h7_of_match,
		.pm = pm_ptr(&s5k4h7_pm_ops),
	},
	.probe = s5k4h7_probe,
	.remove = s5k4h7_remove,
};
module_i2c_driver(s5k4h7_driver);

MODULE_DESCRIPTION("Samsung S5K4H7 sensor driver");
MODULE_LICENSE("GPL");
