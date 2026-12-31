# SPDX-License-Identifier: GPL-2.0-only
obj-$(CONFIG_MTK_CONNSYS) += btif.o

btif-y := common/btif_dma_plat.o \
	common/btif_plat.o \
	common/mtk_btif.o \
	common/mtk_btif_exp.o

ccflags-y += -I$(srctree)/drivers/misc/mediatek/btif/common/inc \
	-I$(srctree)/drivers/misc/mediatek/btif/common/plat_inc \
	-I$(srctree)/drivers/misc/mediatek/btif/common \
	-DBTIF_DBG_SUPPORT=0 \
	-DCONNSYS_QUIET
