// SPDX-License-Identifier: GPL-2.0-only
/*
 * Will Semiconductor WL2868C, seven LDOs for camera modules
 *
 * Copyright (c) 2020 XiaoMi, Inc.
 * Copyright (c) 2027 Aeron
 */

#include <linux/i2c.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>

#define WL2868C_REG_DISCHARGE	0x02
#define WL2868C_REG_VSET(n)	(0x02 + (n))	/* LDO1 to LDO7 */
#define WL2868C_REG_ENABLE	0x0e

static const struct regulator_ops wl2868c_ops = {
	.list_voltage = regulator_list_voltage_linear,
	.map_voltage = regulator_map_voltage_linear,
	.set_voltage_sel = regulator_set_voltage_sel_regmap,
	.get_voltage_sel = regulator_get_voltage_sel_regmap,
	.enable = regulator_enable_regmap,
	.disable = regulator_disable_regmap,
	.is_enabled = regulator_is_enabled_regmap,
	.set_active_discharge = regulator_set_active_discharge_regmap,
};

#define WL2868C_LDO(_num, _min, _n, _supply)				\
	{								\
		.name = "ldo" #_num,					\
		.of_match = "ldo" #_num,				\
		.regulators_node = "regulators",			\
		.supply_name = _supply,					\
		.id = (_num) - 1,					\
		.type = REGULATOR_VOLTAGE,				\
		.owner = THIS_MODULE,					\
		.ops = &wl2868c_ops,					\
		.min_uV = _min,						\
		.uV_step = 8000,					\
		.n_voltages = _n,					\
		.vsel_reg = WL2868C_REG_VSET(_num),			\
		.vsel_mask = 0xff,					\
		.enable_reg = WL2868C_REG_ENABLE,			\
		.enable_mask = BIT((_num) - 1),				\
		.enable_time = 500,					\
		.active_discharge_reg = WL2868C_REG_DISCHARGE,		\
		.active_discharge_mask = BIT((_num) - 1),		\
		.active_discharge_on = BIT((_num) - 1),			\
	}

static const struct regulator_desc wl2868c_regulators[] = {
	WL2868C_LDO(1, 496000, 162, "vin12"),
	WL2868C_LDO(2, 496000, 162, "vin12"),
	WL2868C_LDO(3, 1504000, 238, "vin34"),
	WL2868C_LDO(4, 1504000, 238, "vin34"),
	WL2868C_LDO(5, 1504000, 238, "vin5"),
	WL2868C_LDO(6, 1504000, 238, "vin6"),
	WL2868C_LDO(7, 1504000, 238, "vin7"),
};

static const struct regmap_config wl2868c_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0x25,
};

static int wl2868c_probe(struct i2c_client *i2c)
{
	struct regulator_config config = { .dev = &i2c->dev };
	struct regulator_dev *rdev;
	struct regmap *regmap;
	unsigned int val;
	int i, ret;

	regmap = devm_regmap_init_i2c(i2c, &wl2868c_regmap_config);
	if (IS_ERR(regmap))
		return dev_err_probe(&i2c->dev, PTR_ERR(regmap),
				     "no regmap\n");

	ret = regmap_read(regmap, WL2868C_REG_ENABLE, &val);
	if (ret)
		return dev_err_probe(&i2c->dev, ret, "no answer\n");

	config.regmap = regmap;
	for (i = 0; i < ARRAY_SIZE(wl2868c_regulators); i++) {
		rdev = devm_regulator_register(&i2c->dev,
					       &wl2868c_regulators[i], &config);
		if (IS_ERR(rdev))
			return dev_err_probe(&i2c->dev, PTR_ERR(rdev),
					     "cannot register %s\n",
					     wl2868c_regulators[i].name);
	}

	return 0;
}

static const struct of_device_id wl2868c_of_match[] = {
	{ .compatible = "willsemi,wl2868c" },
	{ }
};
MODULE_DEVICE_TABLE(of, wl2868c_of_match);

static struct i2c_driver wl2868c_driver = {
	.driver = {
		.name = "wl2868c",
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,
		.of_match_table = wl2868c_of_match,
	},
	.probe = wl2868c_probe,
};
module_i2c_driver(wl2868c_driver);

MODULE_DESCRIPTION("Will Semiconductor WL2868C regulator driver");
MODULE_LICENSE("GPL");
