/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef __SOC_MEDIATEK_MT6877_PM_DOMAINS_H
#define __SOC_MEDIATEK_MT6877_PM_DOMAINS_H

#include <dt-bindings/power/mt6877-power.h>

#include "mtk-pm-domains.h"

#define MT6877_MD_PROT_STEP1_0_MASK	BIT(7)
#define MT6877_MD_PROT_STEP2_0_MASK	(BIT(2) | BIT(16) | BIT(24))
#define MT6877_CONN_PROT_STEP1_0_MASK	(BIT(13) | BIT(18))
#define MT6877_CONN_PROT_STEP2_0_MASK	(BIT(14) | BIT(19))
#define MT6877_AUDIO_PROT_STEP1_0_MASK	BIT(4)
#define MT6877_CAM_PROT_STEP1_0_MASK	BIT(0)
#define MT6877_CAM_PROT_STEP1_1_MASK	(BIT(0) | BIT(2))
#define MT6877_CAM_PROT_STEP2_0_MASK	BIT(22)
#define MT6877_CAM_PROT_STEP2_1_MASK	(BIT(1) | BIT(3))
#define MT6877_MFG1_PROT_STEP1_0_MASK	GENMASK(6, 5)
#define MT6877_MFG1_PROT_STEP2_0_MASK	GENMASK(22, 21)

static const struct scpsys_domain_data scpsys_domain_data_mt6877_camera[] = {
	[MT6877_POWER_DOMAIN_CONN] = {
		.name = "conn",
		.sta_mask = BIT(1),
		.ctl_offs = 0x0e04,
		.bp_cfg = {
			BUS_PROT_WR_IGN(INFRA, MT6877_CONN_PROT_STEP1_0_MASK,
					0x02a0, 0x02a4, 0x0228),
			BUS_PROT_WR_IGN(INFRA, MT6877_CONN_PROT_STEP2_0_MASK,
					0x02a0, 0x02a4, 0x0228),
		},
		.pwr_sta_offs = 0x0ef0,
		.pwr_sta2nd_offs = 0x0ef4,
		.caps = MTK_SCPD_KEEP_DEFAULT_OFF | MTK_SCPD_ACTIVE_WAKEUP,
	},
	[MT6877_POWER_DOMAIN_AUDIO] = {
		.name = "audio",
		.sta_mask = BIT(21),
		.ctl_offs = 0x0e54,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.bp_cfg = {
			BUS_PROT_WR_IGN(INFRA, MT6877_AUDIO_PROT_STEP1_0_MASK,
					0x0714, 0x0718, 0x0724),
		},
		.pwr_sta_offs = 0x0ef0,
		.pwr_sta2nd_offs = 0x0ef4,
	},
	[MT6877_POWER_DOMAIN_CAM] = {
		.name = "cam",
		.sta_mask = BIT(23),
		.ctl_offs = 0x0e5c,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.bp_cfg = {
			BUS_PROT_WR_IGN(INFRA, MT6877_CAM_PROT_STEP1_0_MASK,
					0x0714, 0x0718, 0x0724),
			BUS_PROT_WR_IGN(INFRA, MT6877_CAM_PROT_STEP1_1_MASK,
					0x02d4, 0x02d8, 0x02ec),
			BUS_PROT_WR_IGN(INFRA, MT6877_CAM_PROT_STEP2_0_MASK,
					0x02a8, 0x02ac, 0x0258),
			BUS_PROT_WR_IGN(INFRA, MT6877_CAM_PROT_STEP2_1_MASK,
					0x02d4, 0x02d8, 0x02ec),
		},
		.pwr_sta_offs = 0x0ef0,
		.pwr_sta2nd_offs = 0x0ef4,
	},
	[MT6877_POWER_DOMAIN_CAM_RAWA] = {
		.name = "cam_rawa",
		.sta_mask = BIT(24),
		.ctl_offs = 0x0e60,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.pwr_sta_offs = 0x0ef0,
		.pwr_sta2nd_offs = 0x0ef4,
	},
	[MT6877_POWER_DOMAIN_CAM_RAWB] = {
		.name = "cam_rawb",
		.sta_mask = BIT(25),
		.ctl_offs = 0x0e64,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.pwr_sta_offs = 0x0ef0,
		.pwr_sta2nd_offs = 0x0ef4,
	},
	[MT6877_POWER_DOMAIN_CSI] = {
		.name = "csi",
		.sta_mask = BIT(30),
		.ctl_offs = 0x0e78,
		.pwr_sta_offs = 0x0ef0,
		.pwr_sta2nd_offs = 0x0ef4,
	},
	[MT6877_POWER_DOMAIN_MFG0] = {
		.name = "mfg0",
		.sta_mask = BIT(0),
		.ctl_offs = 0x0e80,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.pwr_sta_offs = 0x0ef8,
		.pwr_sta2nd_offs = 0x0efc,
		.caps = MTK_SCPD_DOMAIN_SUPPLY,
	},
	[MT6877_POWER_DOMAIN_MFG1] = {
		.name = "mfg1",
		.sta_mask = BIT(1),
		.ctl_offs = 0x0e84,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.bp_cfg = {
			BUS_PROT_WR_IGN(INFRA, MT6877_MFG1_PROT_STEP1_0_MASK,
					0x0714, 0x0718, 0x0724),
			BUS_PROT_WR_IGN(INFRA, MT6877_MFG1_PROT_STEP2_0_MASK,
					0x02a0, 0x02a4, 0x0228),
		},
		.pwr_sta_offs = 0x0ef8,
		.pwr_sta2nd_offs = 0x0efc,
		.caps = MTK_SCPD_DOMAIN_SUPPLY,
	},
	[MT6877_POWER_DOMAIN_MFG2] = {
		.name = "mfg2",
		.sta_mask = BIT(2),
		.ctl_offs = 0x0e88,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.pwr_sta_offs = 0x0ef8,
		.pwr_sta2nd_offs = 0x0efc,
	},
	[MT6877_POWER_DOMAIN_MFG3] = {
		.name = "mfg3",
		.sta_mask = BIT(3),
		.ctl_offs = 0x0e8c,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.pwr_sta_offs = 0x0ef8,
		.pwr_sta2nd_offs = 0x0efc,
	},
	[MT6877_POWER_DOMAIN_MFG4] = {
		.name = "mfg4",
		.sta_mask = BIT(4),
		.ctl_offs = 0x0e90,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.pwr_sta_offs = 0x0ef8,
		.pwr_sta2nd_offs = 0x0efc,
	},
	[MT6877_POWER_DOMAIN_MFG5] = {
		.name = "mfg5",
		.sta_mask = BIT(5),
		.ctl_offs = 0x0e94,
		.sram_pdn_bits = BIT(8),
		.sram_pdn_ack_bits = BIT(12),
		.pwr_sta_offs = 0x0ef8,
		.pwr_sta2nd_offs = 0x0efc,
	},
	[MT6877_POWER_DOMAIN_MD] = {
		.name = "md",
		.sta_mask = BIT(0),
		.ctl_offs = 0x0e00,
		.bp_cfg = {
			BUS_PROT_WR_IGN(INFRA, MT6877_MD_PROT_STEP1_0_MASK,
					0x02a0, 0x02a4, 0x0228),
			BUS_PROT_WR_IGN(INFRA, MT6877_MD_PROT_STEP2_0_MASK,
					0x0b84, 0x0b88, 0x0b90),
		},
		.ext_buck_iso_offs = 0x0ee8,
		.ext_buck_iso_mask = GENMASK(1, 0),
		.pwr_sta_offs = 0x0ef0,
		.pwr_sta2nd_offs = 0x0ef4,
		.caps = MTK_SCPD_MODEM_PWRSEQ | MTK_SCPD_EXT_BUCK_ISO,
	},
};

static const struct scpsys_soc_data mt6877_camera_scpsys_data = {
	.domains_data = scpsys_domain_data_mt6877_camera,
	.num_domains = MT6877_POWER_DOMAIN_NR,
};

#endif /* __SOC_MEDIATEK_MT6877_PM_DOMAINS_H */
