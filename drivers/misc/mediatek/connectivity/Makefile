# SPDX-License-Identifier: GPL-2.0-only
obj-$(CONFIG_MTK_CONNSYS) += conninfra.o connfem/ bt/ gps/ wlan/adaptor/ wlan/core/gen4m/

conninfra-y := common/connectivity_build_in_adapter.o \
	common/wmt_build_in_adapter.o \
	power_throttling/adapter.o \
	power_throttling/core.o \
	conninfra/adaptor/conn_kern_adaptor.o \
	conninfra/adaptor/conninfra_dev.o \
	conninfra/adaptor/connsyslog/connsyslog_to_user.o \
	conninfra/adaptor/connsyslog/fw_log_mcu.o \
	conninfra/adaptor/coredump/conndump_netlink.o \
	conninfra/base/msg_thread.o \
	conninfra/base/osal.o \
	conninfra/base/osal_dbg.o \
	conninfra/base/ring.o \
	conninfra/conf/conninfra_conf.o \
	conninfra/conn_drv/connv2/core/conninfra_core.o \
	conninfra/conn_drv/connv2/debug_utility/conninfra_dbg.o \
	conninfra/conn_drv/connv2/debug_utility/connsyslog/connsyslog.o \
	conninfra/conn_drv/connv2/debug_utility/connsyslog/ring_emi.o \
	conninfra/conn_drv/connv2/debug_utility/coredump/connsys_coredump.o \
	conninfra/conn_drv/connv2/debug_utility/coredump/coredump_mng.o \
	conninfra/conn_drv/connv2/debug_utility/metlog/metlog.o \
	conninfra/conn_drv/connv2/drv_init/bluetooth_drv_init.o \
	conninfra/conn_drv/connv2/drv_init/conn_drv_init.o \
	conninfra/conn_drv/connv2/drv_init/fm_drv_init.o \
	conninfra/conn_drv/connv2/drv_init/gps_drv_init.o \
	conninfra/conn_drv/connv2/drv_init/wlan_drv_init.o \
	conninfra/conn_drv/connv2/platform/clock_mng.o \
	conninfra/conn_drv/connv2/platform/consys_hw.o \
	conninfra/conn_drv/connv2/platform/consys_hw_plat_data.o \
	conninfra/conn_drv/connv2/platform/consys_reg_mng.o \
	conninfra/conn_drv/connv2/platform/emi_mng.o \
	conninfra/conn_drv/connv2/platform/mt6877/mt6877.o \
	conninfra/conn_drv/connv2/platform/mt6877/mt6877_consys_reg.o \
	conninfra/conn_drv/connv2/platform/mt6877/mt6877_coredump.o \
	conninfra/conn_drv/connv2/platform/mt6877/mt6877_emi.o \
	conninfra/conn_drv/connv2/platform/mt6877/mt6877_pmic.o \
	conninfra/conn_drv/connv2/platform/mt6877/mt6877_pos.o \
	conninfra/conn_drv/connv2/platform/pmic_mng.o \
	conninfra/conn_drv/connv2/src/conninfra.o \
	conninfra/conn_drv/connv2/src/connv2_drv.o

ccflags-y += -I$(srctree)/drivers/mmc/core \
	-I$(srctree)/drivers/misc/mediatek/connectivity \
	-I$(srctree)/drivers/misc/mediatek/connectivity/common \
	-I$(srctree)/drivers/misc/mediatek/connectivity/power_throttling \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/base/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conf/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/adaptor/connsyslog \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/adaptor/coredump \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/adaptor/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/src \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/core/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/drv_init/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/platform/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/connsyslog \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/coredump \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/metlog \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv3/src \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/platform/mt6877/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/platform/mt6877/include/CODA \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra \
	-DMTK_WCN_REMOVE_KERNEL_MODULE \
	-DMTK_WCN_BUILT_IN_DRIVER \
	-DCFG_CONNADP_BUILD_IN \
	-DCONNINFRA_PLAT_ALPS=1 \
	-DMTK_CONNINFRA_CLOCK_BUFFER_API_AVAILABLE=1 \
	-DCONNINFRA_DBG_SUPPORT=1 \
	-DCONNINFRA_PLAT_BUILD_MODE=0 \
	-DCONNSYS_QUIET
