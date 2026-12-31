/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __PMIC_LBAT_SERVICE_H__
#define __PMIC_LBAT_SERVICE_H__

#include <linux/err.h>

struct lbat_user;

static inline struct lbat_user *
lbat_user_register(const char *name, unsigned int high, unsigned int low,
		   unsigned int period, void (*callback)(unsigned int volt))
{
	return ERR_PTR(-ENODEV);
}

static inline int lbat_user_set_debounce(struct lbat_user *user,
					 unsigned int high_ms, unsigned int high_n,
					 unsigned int low_ms, unsigned int low_n)
{
	return -ENODEV;
}

static inline int lbat_user_modify_thd_locked(struct lbat_user *user,
					      unsigned int high, unsigned int low,
					      unsigned int period)
{
	return -ENODEV;
}

static inline unsigned int lbat_read_volt(void)
{
	return 0;
}

#endif
