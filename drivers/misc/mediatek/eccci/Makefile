# SPDX-License-Identifier: GPL-2.0-only
ccflags-y += -I$(src) -I$(src)/inc -I$(src)/fsm -I$(src)/hif -I$(src)/port \
	-I$(src)/../ccci_util -I$(src)/../ccmni -DCCCI_KMODULE_ENABLE

obj-$(CONFIG_MTK_CCCI) += ccci_auxadc.o ccci_md_all.o ccci_ccif.o ccci_dpmaif.o

ccci_md_all-y := ccci_core.o ccci_bm.o ccci_modem.o hif/ccci_hif.o port/port_cfg.o port/port_char.o port/port_ctlmsg.o port/port_ipc.o port/port_poller.o port/port_proxy.o port/port_rpc.o port/port_smem.o port/port_sysmsg.o port/ccci_swtp.o port/port_kernel_interface.o fsm/ccci_fsm.o fsm/ccci_fsm_ioctl.o fsm/ccci_fsm_monitor.o fsm/ccci_fsm_poller.o fsm/ccci_fsm_ee.o fsm/ccci_fsm_sys.o fsm/mdee_dumper_v5.o fsm/mdee_dumper_v6.o fsm/mdee_dumper_v1.o fsm/mdee_dumper_v2.o fsm/mdee_dumper_v3.o fsm/modem_sys1.o fsm/md_sys1_platform.o fsm/ap_md_reg_dump.o fsm/ap_md_reg_dump_gen93.o fsm/ap_md_reg_dump_gen95.o fsm/ap_md_reg_dump_gen97.o fsm/ap_md_mem.o

ccci_ccif-y := hif/ccci_ringbuf.o hif/ccci_hif_ccif.o

ccci_dpmaif-y := hif/net_pool.o hif/md_spd_dvfs_fn.o hif/md_spd_dvfs_method.o hif/net_speed.o hif/ccci_dpmaif_com.o hif/ccci_dpmaif_bat.o hif/ccci_dpmaif_debug.o hif/ccci_dpmaif_resv_mem.o hif/ccci_dpmaif_drv_com.o hif/ccci_dpmaif_drv_v1.o hif/ccci_dpmaif_drv_v2.o hif/ccci_dpmaif_drv_v3.o hif/ccci_dpmaif_page_pool.o
