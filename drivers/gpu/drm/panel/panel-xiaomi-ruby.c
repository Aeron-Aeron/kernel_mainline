// SPDX-License-Identifier: GPL-2.0
/*
 * Panel driver for the Xiaomi Ruby (Redmi Note 11 Pro 5G) DSI panels.
 *
 * Three panel variants are supported:
 *   - V1 (m16-42-0d-0a): 1080x2400, DSC video burst, 60/90/120Hz
 *   - V2 (m16-36-02-0b): 1080x2400, DSC video burst, 60/90/120Hz
 *   - V3 (m16-45-02-0c): 1080x2400, DSC video burst, 60/90/120Hz
 *
 * Init sequences taken from the Xiaomi vendor kernel.
 */

#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>
#include <linux/string.h>

#include <drm/display/drm_dsc.h>
#include <drm/drm_connector.h>
#include <drm/drm_crtc.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>

#include <video/mipi_display.h>

struct ruby_panel;

struct ruby_panel_desc {
	const struct drm_display_mode *modes;
	unsigned int num_modes;
	unsigned int width_mm;
	unsigned int height_mm;
	unsigned int bpc;
	unsigned long hs_rate;
	unsigned long mode_flags;
	enum mipi_dsi_pixel_format format;
	unsigned int lanes;
	const struct drm_dsc_config *dsc;
	int (*init)(struct ruby_panel *panel, unsigned int vrefresh);
};

#define RUBY_MAX_BRIGHTNESS		2047
#define RUBY_DEFAULT_BRIGHTNESS		1024

struct ruby_panel {
	struct drm_panel base;
	struct mipi_dsi_device *dsi;
	struct drm_connector *connector;
	const struct ruby_panel_desc *desc;
	struct drm_dsc_config dsc;
	struct regulator *vdd;	 /* panel power (GPIO 167) */
	struct regulator *vddi;	 /* 1.8V I/O power */
	struct regulator *vci;	 /* 3.0V AMOLED VCI analog power */
	struct gpio_desc *reset_gpio;
	struct backlight_device *bl_dev;
	struct mutex lock;
	bool prepared;
	bool asleep;
};

static inline struct ruby_panel *to_ruby_panel(struct drm_panel *panel)
{
	return container_of(panel, struct ruby_panel, base);
}

/* ---------- Panel V1 (m16-42-0d-0a) init ---------- */

static int ruby_panel_v1_init(struct ruby_panel *panel, unsigned int vrefresh)
{
	struct mipi_dsi_multi_context ctx = { .dsi = panel->dsi };
	u8 fps_val = vrefresh == 120 ? 0x02 : (vrefresh == 90 ? 0x01 : 0x00);

	mipi_dsi_dcs_write_seq_multi(&ctx, 0x53, 0x20);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x51, 0x00, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x03, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x35, 0x00);
	mipi_dsi_dcs_write_var_seq_multi(&ctx, 0x6c, fps_val);
	/* PPS */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x70,
		0x11, 0x00, 0x00, 0x89, 0x30, 0x80, 0x09, 0x60,
		0x04, 0x38, 0x00, 0x0c, 0x02, 0x1c, 0x02, 0x1c,
		0x02, 0x00, 0x02, 0x0e, 0x00, 0x20, 0x01, 0x1f,
		0x00, 0x07, 0x00, 0x0c, 0x08, 0xbb, 0x08, 0x7a,
		0x18, 0x00, 0x10, 0xf0, 0x03, 0x0c, 0x20, 0x00,
		0x06, 0x0b, 0x0b, 0x33, 0x0e, 0x1c, 0x2a, 0x38,
		0x46, 0x54, 0x62, 0x69, 0x70, 0x77, 0x79, 0x7b,
		0x7d, 0x7e, 0x01, 0x02, 0x01, 0x00, 0x09, 0x40,
		0x09, 0xbe, 0x19, 0xfc, 0x19, 0xfa, 0x19, 0xf8,
		0x1a, 0x38, 0x1a, 0x78, 0x1a, 0xb6, 0x2a, 0xb6,
		0x2a, 0xf4, 0x2a, 0xf4, 0x4b, 0x34, 0x63, 0x74,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	/* Demura on */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x59, 0x09);
	/* ESD config */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0xaa, 0x10);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xcf, 0x09, 0x87, 0x9d, 0x9c, 0x7f);
	/* AOD */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0xaa, 0x10);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xb6, 0x00, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd0,
		0x84, 0x15, 0x50, 0x14, 0x14, 0x00, 0x29, 0x2c,
		0x0d, 0x32, 0x00, 0x00, 0x2c, 0x23, 0x32, 0x00,
		0x00, 0x00, 0x05, 0x05, 0x0d, 0x0d);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xcc,
		0x00, 0x00, 0x04, 0x37, 0x00, 0x00, 0x09, 0x5f);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0xaa, 0x18);
	/* Round on */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xb0, 0x13);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xb2, 0x13);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0x5a, 0x81);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x65, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf4, 0x03);
	/* Dimming */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0xaa, 0x13);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc8, 0x04);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd0, 0x04);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xe0, 0x04);
	/* GIR off */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0xaa, 0x11);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd5, 0x70, 0x20);
	/* MVDD up */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0xaa, 0x12);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x65, 0x09);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc5, 0x07);
	/* ACM off */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x55, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0xaa, 0x11);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xba, 0x82, 0x10);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x65, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xb0, 0x81);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x57, 0x00);
	/* Horizontal crosstalk optimization */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0xaa, 0x19);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd1,
		0x00, 0x04, 0x04, 0x06, 0x07, 0x08, 0x08, 0x09,
		0x00, 0xfe, 0xfc, 0xfa, 0xfa, 0xf9, 0xf7, 0xf7,
		0x00, 0x04, 0x04, 0x06, 0x07, 0x08, 0x08, 0x09,
		0x00, 0xfe, 0xfc, 0xfa, 0xfa, 0xf9, 0xf7, 0xf7,
		0x00, 0x04, 0x04, 0x06, 0x07, 0x08, 0x08, 0x09,
		0x00, 0xfe, 0xfc, 0xfa, 0xfa, 0xf9, 0xf7, 0xf7);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd2,
		0x00, 0x04, 0x04, 0x07, 0x07, 0x09, 0x09, 0x0a,
		0x00, 0xfc, 0xfc, 0xfa, 0xfa, 0xf9, 0xf7, 0xf7,
		0x00, 0x04, 0x04, 0x07, 0x07, 0x09, 0x09, 0x0a,
		0x00, 0xfc, 0xfc, 0xfa, 0xfa, 0xf9, 0xf7, 0xf7,
		0x00, 0x04, 0x04, 0x07, 0x07, 0x09, 0x09, 0x0a,
		0x00, 0xfc, 0xfc, 0xfa, 0xfa, 0xf9, 0xf7, 0xf7);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd4,
		0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff,
		0x00, 0x01, 0x01, 0x01, 0x02, 0x02, 0x03, 0x03,
		0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff,
		0x00, 0x01, 0x01, 0x01, 0x02, 0x02, 0x03, 0x03,
		0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff,
		0x00, 0x01, 0x01, 0x01, 0x02, 0x02, 0x03, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd5,
		0x00, 0xfe, 0xfe, 0xfe, 0xff, 0xff, 0xff, 0xff,
		0x00, 0x01, 0x01, 0x01, 0x02, 0x02, 0x03, 0x03,
		0x00, 0xfe, 0xfe, 0xfe, 0xff, 0xff, 0xff, 0xff,
		0x00, 0x01, 0x01, 0x01, 0x02, 0x02, 0x03, 0x03,
		0x00, 0xfe, 0xfe, 0xfe, 0xff, 0xff, 0xff, 0xff,
		0x00, 0x01, 0x01, 0x01, 0x02, 0x02, 0x03, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd6,
		0x00, 0x03, 0x02, 0x02, 0x01, 0x00, 0x00, 0x00,
		0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x03, 0x02, 0x02, 0x01, 0x00, 0x00, 0x00,
		0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x03, 0x02, 0x02, 0x01, 0x00, 0x00, 0x00,
		0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00);
	/* Exit HBM splash */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0xaa, 0x10);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd0, 0x84, 0x35);
	/* Page disable */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0x5a, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0xaa, 0x00);

	mipi_dsi_dcs_write_seq_multi(&ctx, MIPI_DCS_EXIT_SLEEP_MODE);
	mipi_dsi_msleep(&ctx, 120);
	mipi_dsi_dcs_write_seq_multi(&ctx, MIPI_DCS_SET_DISPLAY_ON);

	return ctx.accum_err;
}

/* ---------- Panel V2 (m16-36-02-0b) init ---------- */

static int ruby_panel_v2_init(struct ruby_panel *panel, unsigned int vrefresh)
{
	struct mipi_dsi_multi_context ctx = { .dsi = panel->dsi };
	u8 fps_val = (vrefresh == 120 || vrefresh == 90) ? 0x01 : 0x02;

	/* Source optimize */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0xaa, 0x55, 0xa5, 0x80);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x17);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf4, 0x02);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0xaa, 0x55, 0xa5, 0x81);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x13);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf9, 0x01);
	/* VDO mode */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x17, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x71, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x8d,
		0x00, 0x00, 0x04, 0x37, 0x00, 0x00, 0x09, 0x5f);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc0, 0x00, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x02);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd2, 0x00, 0x00, 0x1f);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x0b);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xd2, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xe4, 0x00, 0x10);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x0b);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xe4, 0x00, 0x10);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xe4, 0x20, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x0d);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xe4, 0x20, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc7, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xba, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x04);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x08);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xb5, 0x00);
	/* Video drop time */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0xaa, 0x55, 0xa5, 0x81);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x3c);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf5, 0x81);
	/* LVDET off */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc7, 0x07);
	/* GOA timing and resolution */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xb9, 0x00, 0x04, 0x38);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xbd, 0x09, 0x60);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x2a, 0x00, 0x00, 0x04, 0x37);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x2b, 0x00, 0x00, 0x09, 0x5f);
	/* PPS tables */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x90, 0x03, 0x43);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x91,
		0x89, 0x28, 0x00, 0x14, 0xc2, 0x00, 0x02, 0x0e,
		0x01, 0xe8, 0x00, 0x07, 0x05, 0x0e, 0x05, 0x16,
		0x10, 0xf0);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x93,
		0x89, 0x28, 0x00, 0x14, 0xc2, 0x00, 0x02, 0x0e,
		0x01, 0xe8, 0x00, 0x07, 0x05, 0x0e, 0x05, 0x16,
		0x10, 0xf0);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x95,
		0x89, 0x28, 0x00, 0x14, 0xc2, 0x00, 0x02, 0x0e,
		0x01, 0xe8, 0x00, 0x07, 0x05, 0x0e, 0x05, 0x16,
		0x10, 0xf0);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x97,
		0x89, 0x28, 0x00, 0x14, 0xc2, 0x00, 0x02, 0x0e,
		0x01, 0xe8, 0x00, 0x07, 0x05, 0x0e, 0x05, 0x16,
		0x10, 0xf0);

	mipi_dsi_dcs_write_seq_multi(&ctx, 0x53, 0x20);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x3b, 0x00, 0x0c, 0x00, 0x14);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x35, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x51,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	/* Dimming */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xb2, 0x08);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x05);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xb2, 0x04, 0x04);
	/* Refresh rate (0x02 = 60Hz, 0x01 = 90/120Hz) */
	mipi_dsi_dcs_write_var_seq_multi(&ctx, 0x2f, fps_val);
	/* GIR off */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x5f, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x26, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc0, 0x20);
	/* ESD config */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xbe, 0x47, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x05);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xbe, 0x18);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x0f);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xbe, 0xfb, 0xfb);
	/* Round on */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x07);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc0, 0x87);
	/* ELVDD/ELVSS optimize */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0xaa, 0x55, 0xa5, 0x80);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x31);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xfc, 0x30);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x0a);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xe4, 0x90);
	/* LVDET */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x05);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xcb,
		0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x05);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc7, 0x27, 0x08);
	/* Gamma reload */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xe8, 0x30);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0xaa, 0x55, 0xa5, 0x84);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x21);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf4,
		0xff, 0xff, 0xf9, 0xff, 0xff, 0xff);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x9c);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf4, 0xff, 0xc0);

	mipi_dsi_dcs_write_seq_multi(&ctx, MIPI_DCS_EXIT_SLEEP_MODE);
	mipi_dsi_msleep(&ctx, 80);
	mipi_dsi_dcs_write_seq_multi(&ctx, MIPI_DCS_SET_DISPLAY_ON);

	/* Post-display-on: LVDET on + ESD on + lock */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc7, 0x47);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xbe, 0x47, 0xc5);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x00, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0xaa, 0x55, 0xa5, 0x00);

	return ctx.accum_err;
}

/* ---------- Panel V3 (m16-45-02-0c) init ---------- */

static int ruby_panel_v3_init(struct ruby_panel *panel, unsigned int vrefresh)
{
	struct mipi_dsi_multi_context ctx = { .dsi = panel->dsi };
	u8 fps_val = (vrefresh == 120 || vrefresh == 90) ? 0x01 : 0x02;

	mipi_dsi_dcs_write_seq_multi(&ctx, 0x3b, 0x00, 0x0c, 0x00, 0x34);
	/* Source optimize */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0xaa, 0x55, 0xa5, 0x80);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x19);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf2, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x14);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf4, 0x40);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x17);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf4, 0x02);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x31);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xfc, 0x30);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0xaa, 0x55, 0xa5, 0x81);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x3c);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf5, 0x81);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x13);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf9, 0x01);
	/* LVDET + voltage */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc7, 0x07);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x05);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc7, 0x27, 0x08);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x0a);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xe4, 0x90);
	/* VDO mode */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x17, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x71, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x8d,
		0x00, 0x00, 0x04, 0x37, 0x00, 0x00, 0x09, 0x5f);
	/* Refresh rate (0x02 = 60Hz, 0x01 = 90/120Hz) */
	mipi_dsi_dcs_write_var_seq_multi(&ctx, 0x2f, fps_val);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x2a, 0x00, 0x00, 0x04, 0x37);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x2b, 0x00, 0x00, 0x09, 0x5f);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x03, 0x00);
	/* PPS tables */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x90, 0x03, 0x43);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x91,
		0x89, 0x28, 0x00, 0x14, 0xc2, 0x00, 0x02, 0x0e,
		0x01, 0xe8, 0x00, 0x07, 0x05, 0x0e, 0x05, 0x16,
		0x10, 0xf0);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x93,
		0x89, 0x28, 0x00, 0x14, 0xc2, 0x00, 0x02, 0x0e,
		0x01, 0xe8, 0x00, 0x07, 0x05, 0x0e, 0x05, 0x16,
		0x10, 0xf0);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x95,
		0x89, 0x28, 0x00, 0x14, 0xc2, 0x00, 0x02, 0x0e,
		0x01, 0xe8, 0x00, 0x07, 0x05, 0x0e, 0x05, 0x16,
		0x10, 0xf0);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x97,
		0x89, 0x28, 0x00, 0x14, 0xc2, 0x00, 0x02, 0x0e,
		0x01, 0xe8, 0x00, 0x07, 0x05, 0x0e, 0x05, 0x16,
		0x10, 0xf0);

	mipi_dsi_dcs_write_seq_multi(&ctx, 0x51,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00);
	/* Dimming */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xb2, 0x09);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x05);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xb2, 0x04, 0x04);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x53, 0x20);
	/* GIR */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc0, 0x54);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x26, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x5f, 0x01);
	/* Page unlock */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x00, 0x00);
	/* ESD */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xbe, 0x47);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x13);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xbe, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x05);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xbe, 0x18);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x0f);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xbe, 0xfb, 0xfb);
	/* Gamma reload */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xe8, 0x30);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0xaa, 0x55, 0xa5, 0x84);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x21);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf4,
		0xff, 0xff, 0xf9, 0xff, 0xff, 0xff);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x35, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x9c);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf4, 0xff, 0xc0);
	/* CRC off */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x57, 0x00);

	mipi_dsi_dcs_write_seq_multi(&ctx, MIPI_DCS_EXIT_SLEEP_MODE);
	mipi_dsi_msleep(&ctx, 80);
	mipi_dsi_dcs_write_seq_multi(&ctx, MIPI_DCS_SET_DISPLAY_ON);

	/* Post-display-on: LVDET on + ESD on + lock */
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x01);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x03);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xc7, 0x47);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x08, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0x6f, 0x13);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xbe, 0xc5);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xf0, 0x55, 0xaa, 0x52, 0x00, 0x00);
	mipi_dsi_dcs_write_seq_multi(&ctx, 0xff, 0xaa, 0x55, 0xa5, 0x00);

	return ctx.accum_err;
}

/* ---------- Display modes ---------- */

/* Panel V1 modes (Visionox / CSOT Panel 42) */
static const struct drm_display_mode ruby_v1_modes[] = {
	{ /* 60Hz (preferred, matches Little Kernel handoff) */
		.clock = 328029,
		.hdisplay = 1080,
		.hsync_start = 1080 + 20,
		.hsync_end = 1080 + 20 + 8,
		.htotal = 1080 + 20 + 8 + 16,
		.vdisplay = 2400,
		.vsync_start = 2400 + 2452,
		.vsync_end = 2400 + 2452 + 4,
		.vtotal = 2400 + 2452 + 4 + 8,
	},
	{ /* 120Hz */
		.clock = 328029,
		.hdisplay = 1080,
		.hsync_start = 1080 + 20,
		.hsync_end = 1080 + 20 + 8,
		.htotal = 1080 + 20 + 8 + 16,
		.vdisplay = 2400,
		.vsync_start = 2400 + 20,
		.vsync_end = 2400 + 20 + 4,
		.vtotal = 2400 + 20 + 4 + 8,
	},
	{ /* 90Hz */
		.clock = 327759,
		.hdisplay = 1080,
		.hsync_start = 1080 + 20,
		.hsync_end = 1080 + 20 + 8,
		.htotal = 1080 + 20 + 8 + 16,
		.vdisplay = 2400,
		.vsync_start = 2400 + 828,
		.vsync_end = 2400 + 828 + 4,
		.vtotal = 2400 + 828 + 4 + 8,
	},
};

/* Panel V2 modes */
static const struct drm_display_mode ruby_v2_modes[] = {
	{ /* 120Hz (preferred) */
		.clock = 328029,
		.hdisplay = 1080,
		.hsync_start = 1080 + 20,
		.hsync_end = 1080 + 20 + 8,
		.htotal = 1080 + 20 + 8 + 16,
		.vdisplay = 2400,
		.vsync_start = 2400 + 20,
		.vsync_end = 2400 + 20 + 4,
		.vtotal = 2400 + 20 + 4 + 8,
	},
	{ /* 90Hz */
		.clock = 325201,
		.hdisplay = 1080,
		.hsync_start = 1080 + 28,
		.hsync_end = 1080 + 28 + 8,
		.htotal = 1080 + 28 + 8 + 16,
		.vdisplay = 2400,
		.vsync_start = 2400 + 780,
		.vsync_end = 2400 + 780 + 4,
		.vtotal = 2400 + 780 + 4 + 8,
	},
	{ /* 60Hz */
		.clock = 328029,
		.hdisplay = 1080,
		.hsync_start = 1080 + 20,
		.hsync_end = 1080 + 20 + 8,
		.htotal = 1080 + 20 + 8 + 16,
		.vdisplay = 2400,
		.vsync_start = 2400 + 2452,
		.vsync_end = 2400 + 2452 + 4,
		.vtotal = 2400 + 2452 + 4 + 8,
	},
};

/* Panel V3 modes */
static const struct drm_display_mode ruby_v3_modes[] = {
	{ /* 120Hz (preferred) */
		.clock = 331162,
		.hdisplay = 1080,
		.hsync_start = 1080 + 20,
		.hsync_end = 1080 + 20 + 8,
		.htotal = 1080 + 20 + 8 + 16,
		.vdisplay = 2400,
		.vsync_start = 2400 + 52,
		.vsync_end = 2400 + 52 + 4,
		.vtotal = 2400 + 52 + 4 + 8,
	},
	{ /* 90Hz */
		.clock = 328316,
		.hdisplay = 1080,
		.hsync_start = 1080 + 20,
		.hsync_end = 1080 + 20 + 8,
		.htotal = 1080 + 20 + 8 + 16,
		.vdisplay = 2400,
		.vsync_start = 2400 + 822,
		.vsync_end = 2400 + 822 + 4,
		.vtotal = 2400 + 822 + 4 + 8,
	},
	{ /* 60Hz */
		.clock = 331162,
		.hdisplay = 1080,
		.hsync_start = 1080 + 20,
		.hsync_end = 1080 + 20 + 8,
		.htotal = 1080 + 20 + 8 + 16,
		.vdisplay = 2400,
		.vsync_start = 2400 + 2516,
		.vsync_end = 2400 + 2516 + 4,
		.vtotal = 2400 + 2516 + 4 + 8,
	},
};

/* ---------- Panel descriptors ---------- */

/* The stock drivers use an 831 MHz lane rate for each DSC panel variant. */

#define RUBY_DSC_BPG_OFS(x) ((x) & DSC_RANGE_BPG_OFFSET_MASK)

#define RUBY_DSC_COMMON_CONFIG					\
	.dsc_version_major = 1,					\
	.dsc_version_minor = 1,					\
	.line_buf_depth = 9,					\
	.bits_per_component = 8,				\
	.convert_rgb = true,					\
	.block_pred_enable = true,				\
	.bits_per_pixel = 128,					\
	.pic_width = 1080,					\
	.pic_height = 2400,					\
	.slice_count = 2,					\
	.slice_width = 540,					\
	.slice_chunk_size = 540,				\
	.initial_xmit_delay = 512,				\
	.initial_dec_delay = 526,				\
	.initial_scale_value = 32,				\
	.scale_decrement_interval = 7,				\
	.first_line_bpg_offset = 12,				\
	.initial_offset = 6144,					\
	.final_offset = 4336,					\
	.flatness_min_qp = 3,					\
	.flatness_max_qp = 12,					\
	.rc_model_size = 8192,					\
	.rc_edge_factor = 6,					\
	.rc_quant_incr_limit0 = 11,				\
	.rc_quant_incr_limit1 = 11,				\
	.rc_tgt_offset_high = 3,				\
	.rc_tgt_offset_low = 3,					\
	.rc_buf_thresh = {					\
		14, 28, 42, 56, 70, 84, 98,			\
		105, 112, 119, 121, 123, 125, 126		\
	}

#define RUBY_DSC_RC_RANGES_BASE					\
	{ 0, 4, RUBY_DSC_BPG_OFS(2) },				\
	{ 0, 4, RUBY_DSC_BPG_OFS(0) },				\
	{ 1, 5, RUBY_DSC_BPG_OFS(0) },				\
	{ 1, 6, RUBY_DSC_BPG_OFS(-2) },				\
	{ 3, 7, RUBY_DSC_BPG_OFS(-4) },				\
	{ 3, 7, RUBY_DSC_BPG_OFS(-6) },				\
	{ 3, 7, RUBY_DSC_BPG_OFS(-8) },				\
	{ 3, 8, RUBY_DSC_BPG_OFS(-8) },				\
	{ 3, 9, RUBY_DSC_BPG_OFS(-8) },				\
	{ 3, 10, RUBY_DSC_BPG_OFS(-10) }

static const struct drm_dsc_config ruby_v1_dsc_config = {
	RUBY_DSC_COMMON_CONFIG,
	.slice_height = 12,
	.scale_increment_interval = 287,
	.nfl_bpg_offset = 2235,
	.slice_bpg_offset = 2170,
	.rc_range_params = {
		RUBY_DSC_RC_RANGES_BASE,
		{ 5, 10, RUBY_DSC_BPG_OFS(-10) },
		{ 5, 11, RUBY_DSC_BPG_OFS(-12) },
		{ 5, 11, RUBY_DSC_BPG_OFS(-12) },
		{ 9, 12, RUBY_DSC_BPG_OFS(-12) },
		{ 12, 13, RUBY_DSC_BPG_OFS(-12) },
	},
};

static const struct drm_dsc_config ruby_v2_dsc_config = {
	RUBY_DSC_COMMON_CONFIG,
	.slice_height = 20,
	.scale_increment_interval = 488,
	.nfl_bpg_offset = 1294,
	.slice_bpg_offset = 1302,
	.rc_range_params = {
		RUBY_DSC_RC_RANGES_BASE,
		{ 5, 11, RUBY_DSC_BPG_OFS(-10) },
		{ 5, 12, RUBY_DSC_BPG_OFS(-12) },
		{ 5, 13, RUBY_DSC_BPG_OFS(-12) },
		{ 7, 13, RUBY_DSC_BPG_OFS(-12) },
		{ 13, 15, RUBY_DSC_BPG_OFS(-12) },
	},
};

#define RUBY_DSI_MODE_FLAGS \
	(MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_BURST | \
	 MIPI_DSI_MODE_LPM | MIPI_DSI_CLOCK_NON_CONTINUOUS)

static const struct ruby_panel_desc ruby_panel_v1_desc = {
	.modes = ruby_v1_modes,
	.num_modes = ARRAY_SIZE(ruby_v1_modes),
	.width_mm = 70,
	.height_mm = 155,
	.bpc = 8,
	.hs_rate = 831000000,
	.lanes = 4,
	.format = MIPI_DSI_FMT_RGB888,
	.mode_flags = RUBY_DSI_MODE_FLAGS,
	.dsc = &ruby_v1_dsc_config,
	.init = ruby_panel_v1_init,
};

static const struct ruby_panel_desc ruby_panel_v2_desc = {
	.modes = ruby_v2_modes,
	.num_modes = ARRAY_SIZE(ruby_v2_modes),
	.width_mm = 70,
	.height_mm = 155,
	.bpc = 8,
	.hs_rate = 831000000,
	.lanes = 4,
	.format = MIPI_DSI_FMT_RGB888,
	.mode_flags = RUBY_DSI_MODE_FLAGS,
	.dsc = &ruby_v2_dsc_config,
	.init = ruby_panel_v2_init,
};

static const struct ruby_panel_desc ruby_panel_v3_desc = {
	.modes = ruby_v3_modes,
	.num_modes = ARRAY_SIZE(ruby_v3_modes),
	.width_mm = 70,
	.height_mm = 155,
	.bpc = 8,
	.hs_rate = 831000000,
	.lanes = 4,
	.format = MIPI_DSI_FMT_RGB888,
	.mode_flags = RUBY_DSI_MODE_FLAGS,
	.dsc = &ruby_v2_dsc_config,
	.init = ruby_panel_v3_init,
};

/* ---------- Backlight ---------- */

static int ruby_panel_set_brightness_dcs(struct ruby_panel *panel, u16 level)
{
	u8 payload[] = {
		MIPI_DCS_SET_DISPLAY_BRIGHTNESS,
		(level >> 8) & 0xff,
		level & 0xff,
	};
	ssize_t ret;

	ret = mipi_dsi_dcs_write_buffer(panel->dsi, payload, sizeof(payload));
	return ret < 0 ? ret : 0;
}

static int ruby_backlight_update_status(struct backlight_device *bl)
{
	struct ruby_panel *panel = bl_get_data(bl);
	u16 level = backlight_is_blank(bl) ? 0 : bl->props.brightness;
	int ret = 0;

	mutex_lock(&panel->lock);
	if (panel->prepared)
		ret = ruby_panel_set_brightness_dcs(panel, level);
	mutex_unlock(&panel->lock);

	return ret;
}

static int ruby_backlight_get_brightness(struct backlight_device *bl)
{
	if (backlight_is_blank(bl))
		return 0;

	return bl->props.brightness;
}

static const struct backlight_ops ruby_backlight_ops = {
	.update_status = ruby_backlight_update_status,
	.get_brightness = ruby_backlight_get_brightness,
};

/* ---------- Panel ops ---------- */

static unsigned int ruby_panel_current_vrefresh(struct ruby_panel *panel)
{
	struct drm_connector *conn = panel->connector;

	if (conn && conn->state && conn->state->crtc &&
	    conn->state->crtc->state)
		return drm_mode_vrefresh(&conn->state->crtc->state->adjusted_mode);

	return drm_mode_vrefresh(&panel->desc->modes[0]);
}

static void ruby_panel_power_off(struct ruby_panel *panel)
{
	gpiod_set_value_cansleep(panel->reset_gpio, 1);
	usleep_range(1000, 2000);

	regulator_disable(panel->vdd);
	usleep_range(1000, 2000);
	if (panel->vci) {
		regulator_disable(panel->vci);
		usleep_range(1000, 2000);
	}
	regulator_disable(panel->vddi);
	usleep_range(1000, 2000);
}

static int ruby_panel_unprepare(struct drm_panel *drm_panel)
{
	struct ruby_panel *panel = to_ruby_panel(drm_panel);
	struct mipi_dsi_multi_context ctx = { .dsi = panel->dsi };

	mutex_lock(&panel->lock);
	panel->prepared = false;
	mipi_dsi_dcs_write_seq_multi(&ctx, MIPI_DCS_SET_DISPLAY_OFF);
	mipi_dsi_msleep(&ctx, 10);
	mipi_dsi_dcs_write_seq_multi(&ctx, MIPI_DCS_ENTER_SLEEP_MODE);
	mipi_dsi_msleep(&ctx, 120);
	panel->asleep = !ctx.accum_err;
	mutex_unlock(&panel->lock);

	ruby_panel_power_off(panel);

	return 0;
}

static int ruby_panel_prepare(struct drm_panel *drm_panel)
{
	struct ruby_panel *panel = to_ruby_panel(drm_panel);
	unsigned int vrefresh = ruby_panel_current_vrefresh(panel);
	u16 level;
	int ret;

	ret = regulator_enable(panel->vddi);
	if (ret)
		return ret;
	usleep_range(1000, 2000);

	if (panel->vci) {
		ret = regulator_set_voltage(panel->vci, 3000000, 3000000);
		if (ret)
			goto err_vddi;

		ret = regulator_enable(panel->vci);
		if (ret)
			goto err_vddi;
		usleep_range(1000, 2000);
	}

	ret = regulator_enable(panel->vdd);
	if (ret)
		goto err_vci;
	usleep_range(1000, 2000);

	/* Reset pulse: assert reset (1 = low), then deassert (0 = high) */
	gpiod_set_value_cansleep(panel->reset_gpio, 1);
	usleep_range(10000, 11000);
	gpiod_set_value_cansleep(panel->reset_gpio, 0);

	/*
	 * A panel that was awake, as the bootloader leaves it, ignores all
	 * commands for about 250 ms after a reset.
	 */
	msleep(panel->asleep ? 18 : 350);
	panel->asleep = false;

	mutex_lock(&panel->lock);
	ret = panel->desc->init(panel, vrefresh);
	if (!ret) {
		level = RUBY_DEFAULT_BRIGHTNESS;
		if (panel->bl_dev)
			level = backlight_is_blank(panel->bl_dev) ?
				0 : panel->bl_dev->props.brightness;
		ret = ruby_panel_set_brightness_dcs(panel, level);
		if (!ret)
			panel->prepared = true;
	}
	mutex_unlock(&panel->lock);

	if (ret) {
		ruby_panel_power_off(panel);
		return ret;
	}

	return 0;

err_vci:
	if (panel->vci)
		regulator_disable(panel->vci);
err_vddi:
	regulator_disable(panel->vddi);
	return ret;
}

static int ruby_panel_get_modes(struct drm_panel *drm_panel,
				struct drm_connector *connector)
{
	struct ruby_panel *panel = to_ruby_panel(drm_panel);
	const struct ruby_panel_desc *desc = panel->desc;
	unsigned int i;
	int count = 0;

	panel->connector = connector;

	for (i = 0; i < desc->num_modes; i++) {
		struct drm_display_mode *mode;

		mode = drm_mode_duplicate(connector->dev, &desc->modes[i]);
		if (!mode)
			return -ENOMEM;

		drm_mode_set_name(mode);

		mode->type = DRM_MODE_TYPE_DRIVER;
		if (i == 0)
			mode->type |= DRM_MODE_TYPE_PREFERRED;

		drm_mode_probed_add(connector, mode);
		count++;
	}

	connector->display_info.width_mm = desc->width_mm;
	connector->display_info.height_mm = desc->height_mm;
	connector->display_info.bpc = desc->bpc;

	return count;
}

static const struct drm_panel_funcs ruby_panel_funcs = {
	.unprepare = ruby_panel_unprepare,
	.prepare = ruby_panel_prepare,
	.get_modes = ruby_panel_get_modes,
};

/* The bootloader names the panel it brought up on the command line */
static const struct ruby_panel_desc *ruby_panel_from_cmdline(void)
{
	if (strstr(saved_command_line, "m16-42-0d-0a"))
		return &ruby_panel_v1_desc;
	if (strstr(saved_command_line, "m16-36-02-0b"))
		return &ruby_panel_v2_desc;
	if (strstr(saved_command_line, "m16-45-02-0c"))
		return &ruby_panel_v3_desc;

	return NULL;
}

static const struct ruby_panel_desc *ruby_panel_from_gpios(struct device *dev)
{
	struct gpio_descs *gpios;
	int id0, id1;

	gpios = gpiod_get_array(dev, "panel-id", GPIOD_IN);
	if (IS_ERR(gpios))
		return ERR_PTR(PTR_ERR(gpios) == -EBUSY ? -EPROBE_DEFER :
			       PTR_ERR(gpios));
	if (gpios->ndescs != 2) {
		gpiod_put_array(gpios);
		return ERR_PTR(-EINVAL);
	}

	id0 = gpiod_get_value_cansleep(gpios->desc[0]);
	id1 = gpiod_get_value_cansleep(gpios->desc[1]);
	/* The touchscreen reads the same pins */
	gpiod_put_array(gpios);
	if (id0 < 0 || id1 < 0)
		return ERR_PTR(id0 < 0 ? id0 : id1);

	switch (id0 << 1 | id1) {
	case 0:
		return &ruby_panel_v3_desc;
	case 1:
		return &ruby_panel_v2_desc;
	case 2:
		return &ruby_panel_v1_desc;
	default:
		return ERR_PTR(-ENODEV);
	}
}

/* ---------- Probe / remove ---------- */

static int ruby_panel_probe(struct mipi_dsi_device *dsi)
{
	struct ruby_panel *panel;
	const struct ruby_panel_desc *desc;
	struct device *dev = &dsi->dev;
	int ret;

	panel = devm_drm_panel_alloc(dev, struct ruby_panel, base,
				     &ruby_panel_funcs,
				     DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(panel))
		return PTR_ERR(panel);

	desc = ruby_panel_from_cmdline();
	if (!desc)
		desc = ruby_panel_from_gpios(dev);
	if (IS_ERR(desc))
		return dev_err_probe(dev, PTR_ERR(desc),
				     "failed to identify the panel\n");
	panel->desc = desc;
	panel->dsi = dsi;
	mutex_init(&panel->lock);

	dsi->lanes = desc->lanes;
	dsi->format = desc->format;
	dsi->hs_rate = desc->hs_rate;
	dsi->mode_flags = desc->mode_flags;
	if (desc->dsc) {
		panel->dsc = *desc->dsc;
		dsi->dsc = &panel->dsc;
	}

	panel->vddi = devm_regulator_get(dev, "iovcc");
	if (IS_ERR(panel->vddi))
		return dev_err_probe(dev, PTR_ERR(panel->vddi),
				     "failed to get iovcc supply\n");

	panel->vci = devm_regulator_get_optional(dev, "vci");
	if (IS_ERR(panel->vci)) {
		if (PTR_ERR(panel->vci) == -ENODEV)
			panel->vci = NULL;
		else
			return dev_err_probe(dev, PTR_ERR(panel->vci),
					     "failed to get vci supply\n");
	}

	panel->vdd = devm_regulator_get(dev, "power");
	if (IS_ERR(panel->vdd))
		return dev_err_probe(dev, PTR_ERR(panel->vdd),
				     "failed to get power supply\n");

	panel->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(panel->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(panel->reset_gpio),
				     "failed to get reset gpio\n");

	ret = drm_panel_of_backlight(&panel->base);
	if (ret)
		return ret;

	if (!panel->base.backlight) {
		struct backlight_properties props = {
			.type = BACKLIGHT_RAW,
			.brightness = RUBY_DEFAULT_BRIGHTNESS,
			.max_brightness = RUBY_MAX_BRIGHTNESS,
		};

		panel->bl_dev = devm_backlight_device_register(dev,
							       "xiaomi-ruby-backlight",
							       dev, panel,
							       &ruby_backlight_ops,
							       &props);
		if (IS_ERR(panel->bl_dev))
			return dev_err_probe(dev, PTR_ERR(panel->bl_dev),
					     "failed to register backlight\n");
	}

	panel->base.prepare_prev_first = true;

	drm_panel_add(&panel->base);

	mipi_dsi_set_drvdata(dsi, panel);

	ret = mipi_dsi_attach(dsi);
	if (ret) {
		drm_panel_remove(&panel->base);
		return ret;
	}

	return 0;
}

static void ruby_panel_remove(struct mipi_dsi_device *dsi)
{
	struct ruby_panel *panel = mipi_dsi_get_drvdata(dsi);
	int ret;

	ret = mipi_dsi_detach(dsi);
	if (ret < 0)
		dev_err(&dsi->dev, "failed to detach from DSI host: %d\n", ret);

	drm_panel_remove(&panel->base);
}

static const struct of_device_id ruby_panel_of_match[] = {
	{ .compatible = "xiaomi,ruby-panel" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, ruby_panel_of_match);

static struct mipi_dsi_driver ruby_panel_driver = {
	.driver = {
		.name = "panel-xiaomi-ruby",
		.of_match_table = ruby_panel_of_match,
	},
	.probe = ruby_panel_probe,
	.remove = ruby_panel_remove,
};
module_mipi_dsi_driver(ruby_panel_driver);

MODULE_AUTHOR("Aeron-Aeron <aeronrules2@gmail.com>");
MODULE_DESCRIPTION("DRM panel driver for Xiaomi Ruby (MT6877) DSI panels");
MODULE_LICENSE("GPL");
