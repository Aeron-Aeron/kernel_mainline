/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __CONN_EMIMPU_H__
#define __CONN_EMIMPU_H__

#include <linux/arm-smccc.h>
#include <linux/soc/mediatek/mtk_sip_svc.h>

#define CONN_SIP_EMIMPU_CONTROL	MTK_SIP_SMC_CMD(0x50b)

/*
 * Give the application cores (domain 0), the radio (2) and the SCP (3) access
 * to a memory region. All the other masters are locked out.
 */
static inline void conn_emimpu_allow(unsigned int region, phys_addr_t start,
				     phys_addr_t size, bool scp)
{
	struct arm_smccc_res res;
	u32 first = (start >> 16) | (region << 24);
	u32 last = (start + size - 1) >> 16;
	u32 apc = 0;
	int i;

	for (i = 0; i < 8; i++)
		apc |= (i == 0 || i == 2 || (i == 3 && scp) ? 0 : 5) << (3 * i);

	arm_smccc_smc(CONN_SIP_EMIMPU_CONTROL, 0, first, last | (1 << 24),
		      05555555 | (5 << 21), 0, 0, 0, &res);
	arm_smccc_smc(CONN_SIP_EMIMPU_CONTROL, 0, first, last, apc,
		      0, 0, 0, &res);
	if (res.a0)
		pr_debug("memory region %u: %ld\n", region, (long)res.a0);
}

#endif
