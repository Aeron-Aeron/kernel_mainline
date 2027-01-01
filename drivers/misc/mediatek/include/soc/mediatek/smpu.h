/* SPDX-License-Identifier: GPL-2.0-only */
/* The memory protection of this SoC has no driver, so nothing is reported */
#ifndef __RUBY_SMPU_H
#define __RUBY_SMPU_H

static inline void smpu_clear_md_violation(void)
{
}

static inline int mtk_smpu_md_handling_register(void (*cb)(const char *msg))
{
	return 0;
}

#endif
