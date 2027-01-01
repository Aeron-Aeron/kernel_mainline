// SPDX-License-Identifier: GPL-2.0-only
/*
 * 26 MHz outputs of the MediaTek MT6359 PMIC
 *
 * The PMIC holds the crystal oscillator of the board and hands its clock to
 * the other chips. The outputs for the SoC, the modem and the Wi-Fi radio are
 * switched by hardware, the one for the NFC chip is left to software.
 */

#include <linux/bitfield.h>
#include <linux/clk-provider.h>
#include <linux/mfd/mt6397/core.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>

#include <dt-bindings/clock/mediatek,mt6359-clk.h>

#define MT6359_DCXO_CW00		0x788
#define MT6359_DCXO_CW00_SET		0x78a
#define MT6359_DCXO_CW00_CLR		0x78c
#define MT6359_EXTBUF3_MODE		GENMASK(7, 6)
#define MT6359_EXTBUF3_MODE_MANUAL	0
#define MT6359_EXTBUF3_EN		BIT(8)

struct mt6359_clk {
	struct clk_hw hw;
	struct regmap *regmap;
};

static int mt6359_nfc_prepare(struct clk_hw *hw)
{
	struct mt6359_clk *clk = container_of(hw, struct mt6359_clk, hw);
	int ret;

	ret = regmap_write(clk->regmap, MT6359_DCXO_CW00_CLR, MT6359_EXTBUF3_MODE);
	if (ret)
		return ret;

	return regmap_write(clk->regmap, MT6359_DCXO_CW00_SET, MT6359_EXTBUF3_EN);
}

static void mt6359_nfc_unprepare(struct clk_hw *hw)
{
	struct mt6359_clk *clk = container_of(hw, struct mt6359_clk, hw);

	regmap_write(clk->regmap, MT6359_DCXO_CW00_CLR, MT6359_EXTBUF3_EN);
}

static int mt6359_nfc_is_prepared(struct clk_hw *hw)
{
	struct mt6359_clk *clk = container_of(hw, struct mt6359_clk, hw);
	u32 val;
	int ret;

	ret = regmap_read(clk->regmap, MT6359_DCXO_CW00, &val);
	if (ret)
		return ret;

	return (val & MT6359_EXTBUF3_EN) &&
	       FIELD_GET(MT6359_EXTBUF3_MODE, val) == MT6359_EXTBUF3_MODE_MANUAL;
}

static unsigned long mt6359_clk_recalc_rate(struct clk_hw *hw, unsigned long parent_rate)
{
	return 26000000;
}

static const struct clk_ops mt6359_nfc_ops = {
	.prepare = mt6359_nfc_prepare,
	.unprepare = mt6359_nfc_unprepare,
	.is_prepared = mt6359_nfc_is_prepared,
	.recalc_rate = mt6359_clk_recalc_rate,
};

static int mt6359_clk_probe(struct platform_device *pdev)
{
	struct mt6397_chip *chip = dev_get_drvdata(pdev->dev.parent);
	struct device *dev = &pdev->dev;
	struct clk_hw_onecell_data *data;
	struct mt6359_clk *clk;
	int ret;

	clk = devm_kzalloc(dev, sizeof(*clk), GFP_KERNEL);
	data = devm_kzalloc(dev, struct_size(data, hws, 1), GFP_KERNEL);
	if (!clk || !data)
		return -ENOMEM;

	clk->regmap = chip->regmap;
	clk->hw.init = CLK_HW_INIT_NO_PARENT("mt6359_nfc", &mt6359_nfc_ops, 0);

	ret = devm_clk_hw_register(dev, &clk->hw);
	if (ret)
		return ret;

	data->num = 1;
	data->hws[MT6359_CLK_NFC] = &clk->hw;

	device_set_of_node_from_dev(dev, dev->parent);

	return devm_of_clk_add_hw_provider(dev, of_clk_hw_onecell_get, data);
}

static const struct platform_device_id mt6359_clk_ids[] = {
	{ "mt6359-clk" },
	{ }
};
MODULE_DEVICE_TABLE(platform, mt6359_clk_ids);

static struct platform_driver mt6359_clk_driver = {
	.driver = {
		.name = "mt6359-clk",
	},
	.probe = mt6359_clk_probe,
	.id_table = mt6359_clk_ids,
};
module_platform_driver(mt6359_clk_driver);

MODULE_DESCRIPTION("MediaTek MT6359 clock outputs");
MODULE_LICENSE("GPL");
