// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/export.h>
#include <linux/kernel.h>
#include <linux/mutex.h>
#include "bluetooth_drv_init.h"

#if IS_ENABLED(CONFIG_MTK_COMBO_BT)
/*
 * The Bluetooth driver is a module of its own, because it needs symbols from a
 * GKI module. It can be loaded before or after the launcher asks for it.
 */
static DEFINE_MUTEX(bt_init_lock);
static int (*bt_init_fn)(void);
static bool bt_init_wanted;

int conninfra_register_bt_init(int (*fn)(void))
{
	guard(mutex)(&bt_init_lock);
	bt_init_fn = fn;
	return bt_init_wanted ? fn() : 0;
}
EXPORT_SYMBOL_GPL(conninfra_register_bt_init);

static int bt_run_init(void)
{
	guard(mutex)(&bt_init_lock);
	bt_init_wanted = true;
	return bt_init_fn ? bt_init_fn() : 0;
}
#endif

int do_bluetooth_drv_init(int chip_id)
{
	int i_ret = -1;

#if IS_ENABLED(CONFIG_MTK_COMBO_BT)
	pr_info("Start to do bluetooth driver init\n");
	i_ret = bt_run_init();
	pr_info("Finish bluetooth driver init, i_ret:%d\n", i_ret);
#else
	pr_info("CONFIG_MTK_COMBO_BT is not defined\n");
#endif
	return i_ret;
}
