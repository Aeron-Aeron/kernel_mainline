// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2021 MediaTek Inc.
 * Copyright (c) 2026 Aeron
 *
 * MT6877 imp_iic_wrap (I2C) clock driver
 */

#include <linux/clk-provider.h>
#include <linux/mod_devicetable.h>
#include <linux/platform_device.h>

#include "clk-gate.h"
#include "clk-mtk.h"

#include <dt-bindings/clock/mt6877-clk.h>

static const struct mtk_gate_regs imp_iic_cg_regs = {
	.set_ofs = 0xe08,
	.clr_ofs = 0xe04,
	.sta_ofs = 0xe00,
};

#define GATE_IMP_IIC(_id, _name, _parent, _shift)	\
	GATE_MTK(_id, _name, _parent, &imp_iic_cg_regs, _shift, &mtk_clk_gate_ops_setclr)

static const struct mtk_gate impc_clks[] = {
	GATE_IMP_IIC(CLK_IMPC_AP_CLOCK_I2C10, "impc_ap_clock_i2c10", "i2c_ck", 0),
	GATE_IMP_IIC(CLK_IMPC_AP_CLOCK_I2C11, "impc_ap_clock_i2c11", "i2c_ck", 1),
};

static const struct mtk_gate impe_clks[] = {
	GATE_IMP_IIC(CLK_IMPE_AP_CLOCK_I2C3, "impe_ap_clock_i2c3", "i2c_ck", 0),
};

static const struct mtk_gate impn_clks[] = {
	GATE_IMP_IIC(CLK_IMPN_AP_CLOCK_I2C6, "impn_ap_clock_i2c6", "i2c_ck", 0),
};

static const struct mtk_gate imps_clks[] = {
	GATE_IMP_IIC(CLK_IMPS_AP_CLOCK_I2C5, "imps_ap_clock_i2c5", "i2c_ck", 0),
	GATE_IMP_IIC(CLK_IMPS_AP_CLOCK_I2C7, "imps_ap_clock_i2c7", "i2c_ck", 1),
	GATE_IMP_IIC(CLK_IMPS_AP_CLOCK_I2C8, "imps_ap_clock_i2c8", "i2c_ck", 2),
	GATE_IMP_IIC(CLK_IMPS_AP_CLOCK_I2C9, "imps_ap_clock_i2c9", "i2c_ck", 3),
};

static const struct mtk_gate impw_clks[] = {
	GATE_IMP_IIC(CLK_IMPW_AP_CLOCK_I2C0, "impw_ap_clock_i2c0", "i2c_ck", 0),
};

static const struct mtk_gate impws_clks[] = {
	GATE_IMP_IIC(CLK_IMPWS_AP_CLOCK_I2C1, "impws_ap_clock_i2c1", "i2c_ck", 0),
	GATE_IMP_IIC(CLK_IMPWS_AP_CLOCK_I2C2, "impws_ap_clock_i2c2", "i2c_ck", 1),
	GATE_IMP_IIC(CLK_IMPWS_AP_CLOCK_I2C4, "impws_ap_clock_i2c4", "i2c_ck", 2),
};

static const struct mtk_clk_desc impc_desc = {
	.clks = impc_clks,
	.num_clks = ARRAY_SIZE(impc_clks),
};

static const struct mtk_clk_desc impe_desc = {
	.clks = impe_clks,
	.num_clks = ARRAY_SIZE(impe_clks),
};

static const struct mtk_clk_desc impn_desc = {
	.clks = impn_clks,
	.num_clks = ARRAY_SIZE(impn_clks),
};

static const struct mtk_clk_desc imps_desc = {
	.clks = imps_clks,
	.num_clks = ARRAY_SIZE(imps_clks),
};

static const struct mtk_clk_desc impw_desc = {
	.clks = impw_clks,
	.num_clks = ARRAY_SIZE(impw_clks),
};

static const struct mtk_clk_desc impws_desc = {
	.clks = impws_clks,
	.num_clks = ARRAY_SIZE(impws_clks),
};

static const struct of_device_id of_match_clk_mt6877_imp_iic[] = {
	{ .compatible = "mediatek,mt6877-imp_iic_wrap_c", .data = &impc_desc },
	{ .compatible = "mediatek,mt6877-imp_iic_wrap_e", .data = &impe_desc },
	{ .compatible = "mediatek,mt6877-imp_iic_wrap_n", .data = &impn_desc },
	{ .compatible = "mediatek,mt6877-imp_iic_wrap_s", .data = &imps_desc },
	{ .compatible = "mediatek,mt6877-imp_iic_wrap_w", .data = &impw_desc },
	{ .compatible = "mediatek,mt6877-imp_iic_wrap_ws", .data = &impws_desc },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, of_match_clk_mt6877_imp_iic);

static struct platform_driver clk_mt6877_imp_iic_drv = {
	.driver = {
		.name = "clk-mt6877-imp-iic-wrap",
		.of_match_table = of_match_clk_mt6877_imp_iic,
	},
	.probe = mtk_clk_simple_probe,
	.remove = mtk_clk_simple_remove,
};
module_platform_driver(clk_mt6877_imp_iic_drv);

MODULE_DESCRIPTION("MediaTek MT6877 imp_iic_wrap clocks driver");
MODULE_LICENSE("GPL");
