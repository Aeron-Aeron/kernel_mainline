// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2021 MediaTek Inc.
 * Copyright (c) 2026 Aeron
 *
 * MT6877 GPU PLL and MFGCFG clock driver
 */

#include <linux/bits.h>
#include <linux/clk-provider.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/property.h>

#include <dt-bindings/clock/mt6877-clk.h>

#include "clk-gate.h"
#include "clk-mtk.h"
#include "clk-pll.h"

#define MT6877_MFG_PLL_FMAX	(3800UL * MHZ)
#define MT6877_MFG_PLL_FMIN	(1500UL * MHZ)
#define MT6877_MFG_INTEGER_BITS	8

#define MFG_PLL(_id, _name, _reg, _pwr_reg, _pd_reg, _pcw_reg) {	\
		.id = _id,						\
		.name = _name,						\
		.reg = _reg,						\
		.pwr_reg = _pwr_reg,					\
		.en_mask = BIT(0),					\
		.flags = 0,						\
		.rst_bar_mask = 0,					\
		.fmax = MT6877_MFG_PLL_FMAX,				\
		.fmin = MT6877_MFG_PLL_FMIN,				\
		.pcwbits = 22,						\
		.pcwibits = MT6877_MFG_INTEGER_BITS,			\
		.pd_reg = _pd_reg,					\
		.pd_shift = 24,						\
		.tuner_reg = 0,						\
		.tuner_en_reg = 0,					\
		.tuner_en_bit = 0,					\
		.pcw_reg = _pcw_reg,					\
		.pcw_shift = 0,						\
	}

static const struct mtk_pll_data mfg_ao_plls[] = {
	MFG_PLL(CLK_MFG_AO_MFGPLL1, "mfg_ao_mfgpll1", 0x08, 0x14, 0x0c, 0x0c),
	MFG_PLL(CLK_MFG_AO_MFGPLL4, "mfg_ao_mfgpll4", 0x38, 0x44, 0x3c, 0x3c),
};

static const struct mtk_gate_regs mfgcfg_cg_regs = {
	.set_ofs = 0x4,
	.clr_ofs = 0x8,
	.sta_ofs = 0x0,
};

#define GATE_MFGCFG(_id, _name, _parent, _shift)			\
	GATE_MTK_FLAGS(_id, _name, _parent, &mfgcfg_cg_regs, _shift,	\
		       &mtk_clk_gate_ops_setclr, CLK_SET_RATE_PARENT)

static const struct mtk_gate mfgcfg_clks[] = {
	GATE_MFGCFG(CLK_MFGCFG_BG3D, "mfgcfg_bg3d", "mfg_internal2_ck", 0),
};

static const struct mtk_clk_desc mfgcfg_desc = {
	.clks = mfgcfg_clks,
	.num_clks = ARRAY_SIZE(mfgcfg_clks),
	.need_runtime_pm = true,
};

static int clk_mt6877_mfg_ao_probe(struct platform_device *pdev)
{
	struct clk_hw_onecell_data *clk_data;
	struct device_node *node = pdev->dev.of_node;
	int r;

	clk_data = mtk_alloc_clk_data(CLK_MFG_AO_NR_CLK);
	if (!clk_data)
		return -ENOMEM;

	r = mtk_clk_register_plls(&pdev->dev, mfg_ao_plls,
				  ARRAY_SIZE(mfg_ao_plls), clk_data);
	if (r)
		goto free_clk_data;

	r = of_clk_add_hw_provider(node, of_clk_hw_onecell_get, clk_data);
	if (r)
		goto unregister_plls;

	platform_set_drvdata(pdev, clk_data);

	return 0;

unregister_plls:
	mtk_clk_unregister_plls(mfg_ao_plls, ARRAY_SIZE(mfg_ao_plls), clk_data);
free_clk_data:
	mtk_free_clk_data(clk_data);
	return r;
}

static void clk_mt6877_mfg_ao_remove(struct platform_device *pdev)
{
	struct clk_hw_onecell_data *clk_data = platform_get_drvdata(pdev);

	of_clk_del_provider(pdev->dev.of_node);
	mtk_clk_unregister_plls(mfg_ao_plls, ARRAY_SIZE(mfg_ao_plls), clk_data);
	mtk_free_clk_data(clk_data);
}

static int clk_mt6877_mfg_probe(struct platform_device *pdev)
{
	if (device_get_match_data(&pdev->dev))
		return mtk_clk_simple_probe(pdev);

	return clk_mt6877_mfg_ao_probe(pdev);
}

static void clk_mt6877_mfg_remove(struct platform_device *pdev)
{
	if (device_get_match_data(&pdev->dev))
		mtk_clk_simple_remove(pdev);
	else
		clk_mt6877_mfg_ao_remove(pdev);
}

static const struct of_device_id of_match_clk_mt6877_mfg[] = {
	{ .compatible = "mediatek,mt6877-gpu_pll_ctrl" },
	{ .compatible = "mediatek,mt6877-mfgcfg", .data = &mfgcfg_desc },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, of_match_clk_mt6877_mfg);

static struct platform_driver clk_mt6877_mfg_drv = {
	.probe = clk_mt6877_mfg_probe,
	.remove = clk_mt6877_mfg_remove,
	.driver = {
		.name = "clk-mt6877-mfg",
		.of_match_table = of_match_clk_mt6877_mfg,
	},
};
module_platform_driver(clk_mt6877_mfg_drv);

MODULE_DESCRIPTION("MediaTek MT6877 GPU PLL and mfgcfg clocks driver");
MODULE_LICENSE("GPL");
