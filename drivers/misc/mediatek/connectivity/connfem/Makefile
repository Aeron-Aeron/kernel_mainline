# SPDX-License-Identifier: GPL-2.0-only
obj-$(CONFIG_MTK_CONNSYS) += connfem.o

connfem-y := connfem_api.o \
	connfem_container.o \
	connfem_dt_parser.o \
	connfem_epaelna.o \
	connfem_module.o \
	connfem_subsys_bt.o \
	connfem_subsys_wifi.o

ccflags-y += -I$(srctree)/drivers/misc/mediatek/connectivity/connfem/include \
	-I$(srctree)/drivers/misc/mediatek/connectivity/connfem \
	-DMTK_WCN_REMOVE_KERNEL_MODULE \
	-DMTK_WCN_BUILT_IN_DRIVER \
	-DCONNFEM_DBG=1 \
	-DCONNFEM_TEST_ENABLED=0 \
	-DCONNSYS_QUIET
