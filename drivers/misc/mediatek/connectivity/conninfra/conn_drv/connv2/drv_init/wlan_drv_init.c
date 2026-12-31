// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/export.h>
#include <linux/kernel.h>
#include <linux/mutex.h>

#include "wlan_drv_init.h"

/*
 * The Wi-Fi driver is a module of its own, because it needs symbols from a
 * GKI module. It can be loaded before or after the launcher asks for it.
 */
static DEFINE_MUTEX(wlan_init_lock);
static int (*wlan_init_fn)(void);
static bool wlan_init_wanted;

int conninfra_register_wlan_init(int (*fn)(void))
{
	guard(mutex)(&wlan_init_lock);
	wlan_init_fn = fn;
	return wlan_init_wanted ? fn() : 0;
}
EXPORT_SYMBOL_GPL(conninfra_register_wlan_init);

static int wlan_run_init(void)
{
	guard(mutex)(&wlan_init_lock);
	wlan_init_wanted = true;
	return wlan_init_fn ? wlan_init_fn() : 0;
}

int __attribute__((weak)) mtk_wcn_wmt_wifi_init(void)
{
	pr_info("no impl. mtk_wcn_wmt_wifi_init");
	return 0;
}

int do_wlan_drv_init(int chip_id)
{
	int i_ret = 0;
	int ret = 0;

	pr_info("Start to do wlan module init 0x%x\n", chip_id);

	/* WMT-WIFI char dev init */
	ret = mtk_wcn_wmt_wifi_init();
	pr_info("WMT-WIFI char dev init, ret:%d\n", ret);
	i_ret += ret;

	/* WLAN driver init */
	ret = wlan_run_init();
	pr_info("WLAN-GEN4 driver init, ret:%d\n", ret);

	i_ret += ret;

	pr_info("Finish wlan module init\n");

	return i_ret;
}
