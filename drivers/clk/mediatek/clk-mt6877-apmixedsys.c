// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2021 MediaTek Inc.
 * Copyright (c) 2026 Aeron
 *
 * MT6877 apmixedsys PLL clock driver
 * Ported from vendor kernel to mainline API.
 */

#include <dt-bindings/clock/mt6877-clk.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include "clk-gate.h"
#include "clk-mtk.h"
#include "clk-pll.h"

#define MT6877_PLL_FMAX		(3800UL * MHZ)
#define MT6877_PLL_FMIN		(1500UL * MHZ)
#define MT6877_INTEGER_BITS	8

#define PLL(_id, _name, _reg, _pwr_reg, _en_mask, _flags,		\
			_rst_bar_mask, _pcwbits, _pd_reg, _pd_shift,	\
			_tuner_reg, _tuner_en_reg, _tuner_en_bit,	\
			_pcw_reg, _pcw_shift) {				\
		.id = _id,						\
		.name = _name,						\
		.reg = _reg,						\
		.pwr_reg = _pwr_reg,					\
		.en_mask = _en_mask,					\
		.flags = _flags,					\
		.rst_bar_mask = _rst_bar_mask,				\
		.fmax = MT6877_PLL_FMAX,				\
		.fmin = MT6877_PLL_FMIN,				\
		.pcwbits = _pcwbits,					\
		.pcwibits = MT6877_INTEGER_BITS,			\
		.pd_reg = _pd_reg,					\
		.pd_shift = _pd_shift,					\
		.tuner_reg = _tuner_reg,				\
		.tuner_en_reg = _tuner_en_reg,				\
		.tuner_en_bit = _tuner_en_bit,				\
		.pcw_reg = _pcw_reg,					\
		.pcw_shift = _pcw_shift,				\
	}

static const struct mtk_pll_data plls[] = {
	PLL(CLK_APMIXED_ARMPLL_LL, "armpll_ll", 0x0208, 0x0214, BIT(0),
	    PLL_AO, 0, 22, 0x020C, 24, 0, 0, 0, 0x020C, 0),
	PLL(CLK_APMIXED_ARMPLL_BL, "armpll_bl", 0x0218, 0x0224, BIT(0),
	    PLL_AO, 0, 22, 0x021C, 24, 0, 0, 0, 0x021C, 0),
	PLL(CLK_APMIXED_CCIPLL, "ccipll", 0x0238, 0x0244, BIT(0),
	    PLL_AO, 0, 22, 0x023C, 24, 0, 0, 0, 0x023C, 0),
	PLL(CLK_APMIXED_MAINPLL, "mainpll", 0x0350, 0x035C, BIT(0),
	    HAVE_RST_BAR | PLL_AO, BIT(23), 22, 0x0354, 24, 0, 0, 0, 0x0354, 0),
	PLL(CLK_APMIXED_UNIVPLL, "univpll", 0x0308, 0x0314, BIT(0),
	    HAVE_RST_BAR, BIT(23), 22, 0x030C, 24, 0, 0, 0, 0x030C, 0),
	PLL(CLK_APMIXED_MSDCPLL, "msdcpll", 0x0360, 0x036C, BIT(0),
	    0, 0, 22, 0x0364, 24, 0, 0, 0, 0x0364, 0),
	PLL(CLK_APMIXED_MMPLL, "mmpll", 0x03A0, 0x03AC, BIT(0),
	    HAVE_RST_BAR, BIT(23), 22, 0x03A4, 24, 0, 0, 0, 0x03A4, 0),
	PLL(CLK_APMIXED_ADSPPLL, "adsppll", 0x0380, 0x038C, BIT(0),
	    0, 0, 22, 0x0384, 24, 0, 0, 0, 0x0384, 0),
	PLL(CLK_APMIXED_TVDPLL, "tvdpll", 0x0248, 0x0254, BIT(0),
	    0, 0, 22, 0x024C, 24, 0, 0, 0, 0x024C, 0),
	PLL(CLK_APMIXED_APLL1, "apll1", 0x0328, 0x0338, BIT(0),
	    0, 0, 32, 0x032C, 24, 0, 0x00C, 0, 0x0330, 0),
	PLL(CLK_APMIXED_APLL2, "apll2", 0x033C, 0x034C, BIT(0),
	    0, 0, 32, 0x0340, 24, 0, 0x00C, 5, 0x0344, 0),
	PLL(CLK_APMIXED_MPLL, "mpll", 0x0390, 0x039C, BIT(0),
	    PLL_AO, 0, 22, 0x0394, 24, 0, 0, 0, 0x0394, 0),
	PLL(CLK_APMIXED_USBPLL, "usbpll", 0x0318, 0x0324, BIT(0),
	    0, 0, 22, 0x031C, 24, 0, 0, 0, 0x031C, 0),
};

static int clk_mt6877_apmixed_probe(struct platform_device *pdev)
{
	struct clk_hw_onecell_data *clk_data;
	struct device_node *node = pdev->dev.of_node;
	int r;

	clk_data = mtk_alloc_clk_data(CLK_APMIXED_NR_CLK);
	if (!clk_data)
		return -ENOMEM;

	r = mtk_clk_register_plls(&pdev->dev, plls, ARRAY_SIZE(plls), clk_data);
	if (r)
		goto free_clk_data;

	r = of_clk_add_hw_provider(node, of_clk_hw_onecell_get, clk_data);
	if (r)
		goto unregister_plls;

	platform_set_drvdata(pdev, clk_data);

	return r;

unregister_plls:
	mtk_clk_unregister_plls(plls, ARRAY_SIZE(plls), clk_data);
free_clk_data:
	mtk_free_clk_data(clk_data);
	return r;
}

static void clk_mt6877_apmixed_remove(struct platform_device *pdev)
{
	struct device_node *node = pdev->dev.of_node;
	struct clk_hw_onecell_data *clk_data = platform_get_drvdata(pdev);

	of_clk_del_provider(node);
	mtk_clk_unregister_plls(plls, ARRAY_SIZE(plls), clk_data);
	mtk_free_clk_data(clk_data);
}

static const struct of_device_id of_match_clk_mt6877_apmixed[] = {
	{ .compatible = "mediatek,mt6877-apmixedsys" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, of_match_clk_mt6877_apmixed);

static struct platform_driver clk_mt6877_apmixed_drv = {
	.driver = {
		.name = "clk-mt6877-apmixed",
		.of_match_table = of_match_clk_mt6877_apmixed,
	},
	.probe = clk_mt6877_apmixed_probe,
	.remove = clk_mt6877_apmixed_remove,
};
module_platform_driver(clk_mt6877_apmixed_drv);

MODULE_DESCRIPTION("MediaTek MT6877 apmixedsys clocks driver");
MODULE_LICENSE("GPL");
