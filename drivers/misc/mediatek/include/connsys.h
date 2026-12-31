/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Included before every file of the vendor's connectivity drivers, for the
 * things they expect from the vendor kernel.
 */
#ifndef __CONNSYS_H__
#define __CONNSYS_H__

#include <linux/gpio.h>
#include <linux/gpio/consumer.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/printk.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/vmalloc.h>
#include <net/iw_handler.h>
#include <uapi/linux/sched/types.h>

/* They log every step they take */
#ifdef CONNSYS_QUIET
#undef pr_info
#define pr_info pr_debug
#endif

static inline int of_gpio_named_count(const struct device_node *np,
				      const char *name)
{
	return of_count_phandle_with_args(np, name, "#gpio-cells");
}

/* No board with this chip has front end pins on GPIOs */
static inline int of_get_named_gpio(const struct device_node *np,
				    const char *name, int index)
{
	return -ENOSYS;
}

static inline int connsys_setscheduler(struct task_struct *p, int policy,
				       const struct sched_param *param)
{
	struct sched_attr attr = {
		.sched_policy = policy,
		.sched_priority = param->sched_priority,
	};

	return sched_setattr_nocheck(p, &attr);
}
#define sched_setscheduler connsys_setscheduler

static inline char *connsys_strncpy(char *dst, const char *src, size_t size)
{
	strscpy_pad(dst, src, size);

	return dst;
}
#define strncpy connsys_strncpy

/* Wireless extensions are gone, everything goes through cfg80211 */
#define wireless_send_event(dev, cmd, wrqu, extra)	\
	do {						\
		(void)(wrqu);				\
	} while (0)

#endif /* __CONNSYS_H__ */
