# SPDX-License-Identifier: GPL-2.0-only
obj-$(CONFIG_MTK_CONNSYS) += gps_drv.o

gps_drv-y := gps_dl_context.o \
	gps_dl_module.o \
	gps_each_link.o \
	hal/gps_dl_conn_infra.o \
	hal/gps_dl_dma.o \
	hal/gps_dl_hal.o \
	hal/gps_dl_hal_met2_0.o \
	hal/gps_dl_hal_util.o \
	hal/gps_dl_isr.o \
	hal/gps_dl_mcub.o \
	hal/gps_dl_power_ctrl.o \
	hal/gps_dl_zbus.o \
	hal/gps_dsp_fsm.o \
	hw/gps_dl_hw_bgf.o \
	hw/gps_dl_hw_conn_infra.o \
	hw/gps_dl_hw_gps.o \
	hw/gps_dl_hw_power_ctrl.o \
	hw/gps_dl_hw_semaphore.o \
	hw/gps_dl_hw_usrt_apb.o \
	hw/gps_dl_hw_util.o \
	lib/gps_dl_dma_buf.o \
	lib/gps_dl_hist_rec.o \
	lib/gps_dl_hist_rec2.o \
	lib/gps_dl_lib_misc.o \
	lib/gps_dl_name_list.o \
	lib/gps_dl_time_tick.o \
	link/gps_dl_link_event_proc.o \
	link/gps_dl_link_hal_ctrl.o \
	link/gps_dl_link_irq_ctrl.o \
	link/gps_dl_link_state.o \
	link/gps_dl_link_sync.o \
	link/gps_dl_link_util.o \
	link/gps_dl_subsys_reset.o \
	linux/gps_data_link_devices.o \
	linux/gps_dl_ctrld.o \
	linux/gps_dl_emi.o \
	linux/gps_dl_linux.o \
	linux/gps_dl_linux_plat_drv.o \
	linux/gps_dl_linux_reserved_mem.o \
	linux/gps_dl_osal.o \
	linux/gps_dl_procfs.o \
	linux/gps_each_device.o \
	plat/v030/gps_dl_hw_dep_bgf.o \
	plat/v030/gps_dl_hw_dep_debug.o \
	plat/v030/gps_dl_hw_dep_gps.o \
	plat/v030/gps_dl_hw_dep_met2_0.o

ccflags-y += -I$(src)/plat/v030 \
	-I$(src)/plat/v030/inc \
	-I$(src)/plat/v030/hw/inc \
	-I$(src)/inc \
	-I$(src)/linux/inc \
	-I$(src)/link/inc \
	-I$(src)/lib/inc \
	-I$(src)/hal/inc \
	-I$(src)/hw/inc \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/conninfra/conn_drv/connv2/debug_utility/metlog \
	-DMTK_GENERIC_HAL \
	-DGPS_DL_HAS_CONNINFRA_DRV=1 \
	-DCONNSYS_QUIET
