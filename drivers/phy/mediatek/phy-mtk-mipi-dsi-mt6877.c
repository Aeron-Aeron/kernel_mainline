// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2021 MediaTek Inc.
 *
 * MT6877 MIPI D-PHY TX driver adapted for mainline PHY/CCF APIs.
 */

#include "phy-mtk-io.h"
#include "phy-mtk-mipi-dsi.h"

#define MIPITX_LANE_CON			0x000c
#define MIPITX_PRESERVED		0x0014
#define MIPITX_PLL_PWR			0x0028
#define AD_DSI_PLL_SDM_PWR_ON		BIT(0)
#define AD_DSI_PLL_SDM_ISO_EN		BIT(1)

#define MIPITX_PLL_CON0			0x002c
#define MIPITX_PLL_CON1			0x0030
#define RG_DSI_PLL_EN			BIT(4)
#define RG_DSI_PLL_POSDIV		GENMASK(10, 8)
#define MIPITX_PLL_CON4			0x003c
#define MIPITX_SW_CTRL_CON4		0x0060
#define MIPITX_SW_ANA_CK_EN		BIT(8)

#define MIPITX_D2_SW_CTL_EN		0x0144
#define MIPITX_D0_SW_CTL_EN		0x0244
#define MIPITX_CK_CKMODE_EN		0x0328
#define DSI_CK_CKMODE_EN		BIT(0)
#define MIPITX_CK_SW_CTL_EN		0x0344
#define MIPITX_D1_SW_CTL_EN		0x0444
#define MIPITX_D3_SW_CTL_EN		0x0544
#define DSI_SW_CTL_EN			BIT(0)

#define MIPITX_PLL_CON4_MT6877		0x00ff12e0
#define MIPITX_LANE_CON_BG_PWR_ON	0x3fff0180
#define MIPITX_LANE_CON_BG_LPF_EN	0x3fff0080
#define MIPITX_LANE_CON_BG_OFF		0x3fff0100

static const u32 mt6877_lane_sw_ctl_regs[] = {
	MIPITX_D0_SW_CTL_EN,
	MIPITX_D1_SW_CTL_EN,
	MIPITX_D2_SW_CTL_EN,
	MIPITX_D3_SW_CTL_EN,
	MIPITX_CK_SW_CTL_EN,
};

static void mtk_mipi_tx_set_lanes_sw_ctl(void __iomem *base, bool enable)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(mt6877_lane_sw_ctl_regs); i++) {
		void __iomem *reg = base + mt6877_lane_sw_ctl_regs[i];

		if (enable)
			mtk_phy_set_bits(reg, DSI_SW_CTL_EN);
		else
			mtk_phy_clear_bits(reg, DSI_SW_CTL_EN);
	}
}

static int mtk_mipi_tx_pll_prepare(struct clk_hw *hw)
{
	struct mtk_mipi_tx *mipi_tx = mtk_mipi_tx_from_clk_hw(hw);
	void __iomem *base = mipi_tx->regs;
	unsigned int txdiv, txdiv0;
	u64 pcw;

	dev_dbg(mipi_tx->dev, "prepare: %u Hz\n", mipi_tx->data_rate);

	if (mipi_tx->data_rate >= 2000000000U) {
		txdiv = 1;
		txdiv0 = 0;
	} else if (mipi_tx->data_rate >= 1000000000U) {
		txdiv = 2;
		txdiv0 = 1;
	} else if (mipi_tx->data_rate >= 500000000U) {
		txdiv = 4;
		txdiv0 = 2;
	} else if (mipi_tx->data_rate > 250000000U) {
		txdiv = 8;
		txdiv0 = 3;
	} else if (mipi_tx->data_rate >= 125000000U) {
		txdiv = 16;
		txdiv0 = 4;
	} else {
		return -EINVAL;
	}

	writel(0x0, base + MIPITX_PRESERVED);
	writel(MIPITX_PLL_CON4_MT6877, base + MIPITX_PLL_CON4);

	/* Enable bandgap core then low-pass filter */
	writel(MIPITX_LANE_CON_BG_PWR_ON, base + MIPITX_LANE_CON);
	usleep_range(500, 600);
	writel(MIPITX_LANE_CON_BG_LPF_EN, base + MIPITX_LANE_CON);

	/* Keep lane drivers held in SW control until PLL settles */
	mtk_mipi_tx_set_lanes_sw_ctl(base, true);

	mtk_phy_clear_bits(base + MIPITX_PLL_CON1, RG_DSI_PLL_EN);
	mtk_phy_set_bits(base + MIPITX_PLL_PWR, AD_DSI_PLL_SDM_PWR_ON);
	usleep_range(30, 100);
	mtk_phy_clear_bits(base + MIPITX_PLL_PWR, AD_DSI_PLL_SDM_ISO_EN);

	pcw = div_u64(((u64)mipi_tx->data_rate * txdiv) << 24, 26000000);
	writel((u32)pcw, base + MIPITX_PLL_CON0);

	mtk_phy_update_field(base + MIPITX_PLL_CON1, RG_DSI_PLL_POSDIV, txdiv0);
	mtk_phy_set_bits(base + MIPITX_PLL_CON1, RG_DSI_PLL_EN);
	usleep_range(50, 100);

	mtk_phy_set_bits(base + MIPITX_SW_CTRL_CON4, MIPITX_SW_ANA_CK_EN);

	return 0;
}

static void mtk_mipi_tx_pll_unprepare(struct clk_hw *hw)
{
	struct mtk_mipi_tx *mipi_tx = mtk_mipi_tx_from_clk_hw(hw);
	void __iomem *base = mipi_tx->regs;

	mtk_phy_clear_bits(base + MIPITX_PLL_CON1, RG_DSI_PLL_EN);
	mtk_phy_clear_bits(base + MIPITX_SW_CTRL_CON4, MIPITX_SW_ANA_CK_EN);

	mtk_phy_set_bits(base + MIPITX_PLL_PWR, AD_DSI_PLL_SDM_ISO_EN);
	mtk_phy_clear_bits(base + MIPITX_PLL_PWR, AD_DSI_PLL_SDM_PWR_ON);

	writel(MIPITX_LANE_CON_BG_PWR_ON, base + MIPITX_LANE_CON);
	writel(MIPITX_LANE_CON_BG_OFF, base + MIPITX_LANE_CON);
}

static int mtk_mipi_tx_pll_determine_rate(struct clk_hw *hw,
					  struct clk_rate_request *req)
{
	req->rate = clamp_val(req->rate, 125000000, 2500000000ULL);

	return 0;
}

static const struct clk_ops mtk_mipi_tx_pll_ops = {
	.prepare = mtk_mipi_tx_pll_prepare,
	.unprepare = mtk_mipi_tx_pll_unprepare,
	.determine_rate = mtk_mipi_tx_pll_determine_rate,
	.set_rate = mtk_mipi_tx_pll_set_rate,
	.recalc_rate = mtk_mipi_tx_pll_recalc_rate,
};

static void mtk_mipi_tx_enable_signal(struct phy *phy)
{
	struct mtk_mipi_tx *mipi_tx = phy_get_drvdata(phy);
	void __iomem *base = mipi_tx->regs;

	/* Hand lane control back to the DSI host controller */
	mtk_mipi_tx_set_lanes_sw_ctl(base, false);
	mtk_phy_set_bits(base + MIPITX_CK_CKMODE_EN, DSI_CK_CKMODE_EN);
}

static void mtk_mipi_tx_disable_signal(struct phy *phy)
{
	struct mtk_mipi_tx *mipi_tx = phy_get_drvdata(phy);

	mtk_mipi_tx_set_lanes_sw_ctl(mipi_tx->regs, true);
}

const struct mtk_mipitx_data mt6877_mipitx_data = {
	.mipi_tx_clk_ops = &mtk_mipi_tx_pll_ops,
	.mipi_tx_enable_signal = mtk_mipi_tx_enable_signal,
	.mipi_tx_disable_signal = mtk_mipi_tx_disable_signal,
};
