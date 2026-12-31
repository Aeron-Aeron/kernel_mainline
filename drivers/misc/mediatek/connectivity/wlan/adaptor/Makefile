# SPDX-License-Identifier: GPL-2.0-only
obj-$(CONFIG_MTK_CONNSYS) += wmt_wifi.o

wmt_wifi-y := wifi_pwr_on.o \
	wmt_cdev_wifi.o

ccflags-y += -I$(srctree)/net \
	-I$(srctree)/drivers/mmc/core \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/connsyslog \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/coredump \
	-I$(srctree)/drivers/misc/mediatek/connectivity/wlan/adaptor \
	-DMTK_WCN_REMOVE_KERNEL_MODULE \
	-DMTK_WCN_BUILT_IN_DRIVER \
	-DCFG_ANDORID_CONNINFRA_SUPPORT=1 \
	-DCFG_ANDORID_CONNINFRA_COREDUMP_SUPPORT=1 \
	-DCFG_SUPPORT_CONNAC2X=1 \
	-DCFG_MTK_CONNSYS_DEDICATED_LOG_PATH \
	-DWMT_IDC_SUPPORT=1 \
	-DMTK_WCN_WMT_STP_EXP_SYMBOL_ABSTRACT \
	-DCREATE_NODE_DYNAMIC=1 \
	-DCONNSYS_QUIET
