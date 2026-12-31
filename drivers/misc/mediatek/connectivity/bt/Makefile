# SPDX-License-Identifier: GPL-2.0-only
obj-$(CONFIG_MTK_CONNSYS) += btmtk_conn.o

btmtk_conn-y := mt66xx/btif/btmtk_btif_main.o \
	mt66xx/btif/btmtk_char_dev.o \
	mt66xx/btif/btmtk_dbg.o \
	mt66xx/btif/btmtk_dbg_tp_evt_if.o \
	mt66xx/btif/btmtk_irq.o \
	mt66xx/btif/btmtk_mt66xx.o \
	mt66xx/btif/btmtk_queue.o \
	mt66xx/btmtk_fw_log.o \
	mt66xx/btmtk_main.o

ccflags-y += -I$(srctree)/drivers/misc/mediatek/connectivity/common \
	-I$(srctree)/drivers/misc/mediatek/connectivity/power_throttling \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/base/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/metlog \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/connsyslog \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/coredump \
	-I$(srctree)/drivers/misc/mediatek/connectivity/connfem/include \
	-I$(srctree)/drivers/misc/mediatek/btif/common/inc \
	-I$(srctree)/drivers/misc/mediatek/connectivity/bt/mt66xx/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/bt/mt66xx/include/btif \
	-I$(srctree)/drivers/misc/mediatek/connectivity/bt/mt66xx/btif \
	-DMTK_WCN_REMOVE_KERNEL_MODULE \
	-DMTK_WCN_BUILT_IN_DRIVER \
	-DFW_LOG_DEFAULT_ON=1 \
	-DBUILD_QA_DBG=1 \
	-DCONNAC20_CHIPID=6877 \
	-DCHIP_IF_BTIF \
	-DUSE_DEVICE_NODE=0 \
	-DCUSTOMER_FW_UPDATE=0 \
	-DPM_QOS_CONTROL=0 \
	-DCONFIG_MP_WAKEUP_SOURCE_SYSFS_STAT=1 \
	-DCONNSYS_QUIET
