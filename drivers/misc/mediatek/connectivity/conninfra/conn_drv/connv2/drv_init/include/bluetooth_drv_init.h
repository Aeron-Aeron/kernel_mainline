/*  SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#ifndef _BLUETOOTH_DRIVER_INIT_H_
#define _BLUETOOTH_DRIVER_INIT_H_

extern int do_bluetooth_drv_init(int chip_id);
int conninfra_register_bt_init(int (*fn)(void));
#endif
