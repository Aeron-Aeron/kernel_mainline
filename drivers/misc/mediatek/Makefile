# SPDX-License-Identifier: GPL-2.0-only
obj-$(CONFIG_MTK_CCCI) += ccci_util/ ccmni/ eccci/
obj-$(CONFIG_MTK_CONNSYS) += btif/ connectivity/

subdir-ccflags-y += -I$(srctree)/drivers/misc/mediatek/include \
	-include $(srctree)/drivers/misc/mediatek/include/connsys.h \
	-DCONFIG_MTK_COMBO_BT=1 \
	-DCONFIG_MTK_COMBO_WIFI=1 \
	-DCONFIG_MTK_COMBO_CHIP_CONSYS_6877=1

# The vendor code is far from clean
subdir-ccflags-y += -Wno-error -Wno-missing-prototypes -Wno-unused-function \
	-Wno-unused-variable -Wno-unused-value -Wno-unused-result \
	-Wno-format -Wno-format-extra-args -Wno-macro-redefined \
	-Wno-implicit-fallthrough -Wno-sizeof-pointer-memaccess \
	$(call cc-disable-warning, null-pointer-subtraction) \
	$(call cc-disable-warning, logical-op-parentheses) \
	$(call cc-disable-warning, parentheses-equality) \
	$(call cc-disable-warning, dangling-else) \
	$(call cc-disable-warning, cast-function-type-strict)
