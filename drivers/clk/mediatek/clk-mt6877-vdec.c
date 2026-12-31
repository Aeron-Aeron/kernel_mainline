// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2021 MediaTek Inc.
 * Copyright (c) 2026 Aeron
 *
 * MT6877 vdecsys clock driver
 */

#include <linux/clk-provider.h>
#include <linux/mod_devicetable.h>
#include <linux/platform_device.h>

#include "clk-gate.h"
#include "clk-mtk.h"

#include <dt-bindings/clock/mt6877-clk.h>

static const struct mtk_gate_regs vde2_cg_regs = {
	.set_ofs = 0x0,
	.clr_ofs = 0x4,
	.sta_ofs = 0x0,
};

#define GATE_VDE2(_id, _name, _parent, _shift)	\
	GATE_MTK(_id, _name, _parent, &vde2_cg_regs, _shift, &mtk_clk_gate_ops_setclr_inv)

static const struct mtk_gate vde2_clks[] = {
	GATE_VDE2(CLK_VDE2_VDEC_CKEN, "vde2_vdec_cken", "vdec_ck", 0),
};

static const struct mtk_clk_desc vde2_desc = {
	.clks = vde2_clks,
	.num_clks = ARRAY_SIZE(vde2_clks),
};

static const struct of_device_id of_match_clk_mt6877_vdec[] = {
	{ .compatible = "mediatek,mt6877-vdecsys", .data = &vde2_desc },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, of_match_clk_mt6877_vdec);

static struct platform_driver clk_mt6877_vdec_drv = {
	.driver = {
		.name = "clk-mt6877-vdec",
		.of_match_table = of_match_clk_mt6877_vdec,
	},
	.probe = mtk_clk_simple_probe,
	.remove = mtk_clk_simple_remove,
};
module_platform_driver(clk_mt6877_vdec_drv);

MODULE_DESCRIPTION("MediaTek MT6877 vdecsys clocks driver");
MODULE_LICENSE("GPL");
