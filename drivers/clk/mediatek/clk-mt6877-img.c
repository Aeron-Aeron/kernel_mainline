// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2021 MediaTek Inc.
 * Copyright (c) 2026 Aeron
 *
 * MT6877 imgsys clock driver
 */

#include <linux/clk-provider.h>
#include <linux/mod_devicetable.h>
#include <linux/platform_device.h>

#include "clk-gate.h"
#include "clk-mtk.h"

#include <dt-bindings/clock/mt6877-clk.h>

static const struct mtk_gate_regs imgsys_cg_regs = {
	.set_ofs = 0x4,
	.clr_ofs = 0x8,
	.sta_ofs = 0x0,
};

#define GATE_IMG(_id, _name, _parent, _shift)	\
	GATE_MTK(_id, _name, _parent, &imgsys_cg_regs, _shift, &mtk_clk_gate_ops_setclr)

static const struct mtk_gate imgsys1_clks[] = {
	GATE_IMG(CLK_IMGSYS1_LARB9, "imgsys1_larb9", "img1_ck", 0),
	GATE_IMG(CLK_IMGSYS1_DIP, "imgsys1_dip", "img1_ck", 2),
	GATE_IMG(CLK_IMGSYS1_GALS, "imgsys1_gals", "img1_ck", 12),
};

static const struct mtk_gate imgsys2_clks[] = {
	GATE_IMG(CLK_IMGSYS2_LARB9, "imgsys2_larb9", "img1_ck", 0),
	GATE_IMG(CLK_IMGSYS2_LARB10, "imgsys2_larb10", "img1_ck", 1),
	GATE_IMG(CLK_IMGSYS2_MFB, "imgsys2_mfb", "img1_ck", 6),
	GATE_IMG(CLK_IMGSYS2_WPE, "imgsys2_wpe", "img1_ck", 7),
	GATE_IMG(CLK_IMGSYS2_MSS, "imgsys2_mss", "img1_ck", 8),
	GATE_IMG(CLK_IMGSYS2_GALS, "imgsys2_gals", "img1_ck", 12),
};

static const struct mtk_clk_desc imgsys1_desc = {
	.clks = imgsys1_clks,
	.num_clks = ARRAY_SIZE(imgsys1_clks),
};

static const struct mtk_clk_desc imgsys2_desc = {
	.clks = imgsys2_clks,
	.num_clks = ARRAY_SIZE(imgsys2_clks),
};

static const struct of_device_id of_match_clk_mt6877_img[] = {
	{ .compatible = "mediatek,mt6877-imgsys1", .data = &imgsys1_desc },
	{ .compatible = "mediatek,mt6877-imgsys2", .data = &imgsys2_desc },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, of_match_clk_mt6877_img);

static struct platform_driver clk_mt6877_img_drv = {
	.driver = {
		.name = "clk-mt6877-img",
		.of_match_table = of_match_clk_mt6877_img,
	},
	.probe = mtk_clk_simple_probe,
	.remove = mtk_clk_simple_remove,
};
module_platform_driver(clk_mt6877_img_drv);

MODULE_DESCRIPTION("MediaTek MT6877 imgsys clocks driver");
MODULE_LICENSE("GPL");
