// SPDX-License-Identifier: GPL-2.0-only
/*
 * MediaTek MT6877 camera interface
 *
 * The CSI-2 receiver (SENINF) hands the picture of one sensor to CAMSV, which
 * writes it to memory as it is. The image processor is not used.
 *
 * Copyright (C) 2022 MediaTek Inc.
 * Copyright (C) 2027 Aeron
 */

#include <linux/bitfield.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/iommu.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_domain.h>
#include <linux/pm_runtime.h>
#include <media/media-device.h>
#include <media/v4l2-async.h>
#include <media/v4l2-common.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-ioctl.h>
#include <media/v4l2-mc.h>
#include <media/v4l2-subdev.h>
#include <media/videobuf2-dma-contig.h>
#include <media/videobuf2-v4l2.h>

/* Receiver, analog part: two halves per port */
#define PHY_HALF(port, half)		(0x4000 * (port) + 0x1000 * (half))
#define PHY_ANA0			0x00
#define   PHY_ANA0_BG_CORE_EN		BIT(0)
#define   PHY_ANA0_BG_LPF_EN		BIT(1)
#define   PHY_ANA0_DPHY_CKSEL		GENMASK(10, 8)
#define   PHY_ANA0_DPHY_CKMODE		GENMASK(14, 12)
#define   PHY_ANA0_DPHY_CKMODE_L2	BIT(14)
#define   PHY_ANA0_CPHY_EN		BIT(20)
#define   PHY_ANA0_CDR_FIRST_EDGE_EN	GENMASK(22, 21)
#define PHY_ANA1			0x04
#define   PHY_ANA1_MASK			0x00070f77
#define   PHY_ANA1_VREF			0x00020844
#define PHY_ANA2			0x08
#define   PHY_ANA2_MASK			0x77031f1f
#define   PHY_ANA2_VREF			0x44001010
#define PHY_ANA3			0x0c
#define PHY_ANA4			0x10
#define   PHY_ANA_HSRT_MASK		0x00001f1f
#define   PHY_ANA_HSRT			0x00001010
#define PHY_ANA5			0x14
#define   PHY_ANA5_EQ_MASK		0x0000ff7f
#define   PHY_ANA5_EQ_CPHY		0x00000357
#define   PHY_ANA5_EQ_DPHY		0x00000045
#define PHY_ANA6			0x18
#define PHY_ANA7			0x1c
#define   PHY_ANA_CDR_MASK		0x3f3f3f3f
#define   PHY_ANA_CDR			0x00090909
#define PHY_ANA8			0x20
#define   PHY_ANA8_EQ_OS_CAL_EN		GENMASK(21, 16)
#define PHY_ANA9			0x24
#define   PHY_ANA9_RESERVE		GENMASK(31, 16)
#define PHY_ANA_SETTING			0xf0
#define   PHY_ANA_SETTING_RST_MODE	GENMASK(17, 16)

/* Receiver, digital part */
#define PHY_DPHY(port)			(0x4000 * (port) + 0x2000)
#define PHY_DPHY_LANE_EN		0x00
#define   PHY_DPHY_CLK_EN		GENMASK(1, 0)
#define   PHY_DPHY_CLK0_EN		BIT(0)
#define   PHY_DPHY_DATA_EN		GENMASK(11, 8)
#define PHY_DPHY_LANE_SEL		0x04
#define   PHY_DPHY_LANE_SEL_MASK	0x80777707
#define   PHY_DPHY_LANE_SEL_4D1C	0x80403102
#define PHY_DPHY_CLK_HS(n)		(0x10 + 4 * (n))
#define PHY_DPHY_DATA_HS(n)		(0x20 + 4 * (n))
#define   PHY_HS_PREPARE		GENMASK(7, 0)
#define   PHY_HS_TRAIL			GENMASK(15, 8)
#define   PHY_HS_SETTLE			GENMASK(23, 16)
#define   PHY_HS_TRAIL_EN		BIT(29)
#define PHY_CPHY(port)			(0x4000 * (port) + 0x3000)
#define PHY_CPHY_CTRL			0x00
#define   PHY_CPHY_TRIO_EN		GENMASK(3, 0)
#define PHY_CPHY_DETECT_POST		0x18
#define   PHY_CPHY_DATA_VALID_POST_EN	BIT(4)

/* Lanes to camera streams */
#define SENINF_TOP_MUX_CTRL0		0x0010
#define   SENINF_TOP_MUX0_SRC		GENMASK(3, 0)
#define SENINF_TOP_PHY_CTRL(port)	(0x0060 + 4 * (port))
#define   SENINF_TOP_PHY_DPHY_EN	BIT(0)
#define   SENINF_TOP_PHY_CPHY_EN	BIT(1)
#define   SENINF_TOP_PHY_MODE		GENMASK(9, 8)
#define SENINF_CTRL(n)			(0x0200 + 0x1000 * (n))
#define   SENINF_CTRL_EN		BIT(0)
#define SENINF_CSI_CTRL(n)		(0x0210 + 0x1000 * (n))
#define   SENINF_CSI_CTRL_EN		BIT(0)
#define   SENINF_CSI_CTRL_SW_RST	BIT(4)

#define SENINF_CAM_MUX_SRC(n)		(0x0400 + (n) / 4 * 4)
#define   SENINF_CAM_MUX_SRC_MASK(n)	(0xf << ((n) % 4 * 8))
#define SENINF_CAM_MUX_EN		0x0410
#define SENINF_CAM_MUX_OPT(n)		(0x0420 + 4 * (n))
#define SENINF_CAM_MUX_IRQ_STATUS	0x04a8
#define SENINF_CAM_MUX_CHK(n)		(0x0500 + 0x10 * (n))
#define   SENINF_CAM_MUX_CHK_PIX_MODE	GENMASK(1, 0)

#define SENINF_CSI2(n)			(0x0a00 + 0x1000 * (n))
#define CSI2_EN				0x00
#define CSI2_OPT			0x04
#define   CSI2_OPT_CPHY_SEL		BIT(0)
#define CSI2_HDR_MODE			0x08
#define   CSI2_HDR_MODE_MODE		GENMASK(7, 0)
#define   CSI2_HDR_MODE_LEN		GENMASK(10, 8)
#define CSI2_RESYNC_MERGE		0x10
#define   CSI2_RESYNC_MERGE_CYCLE_CNT	BIT(8)
#define CSI2_DI_CTRL(n)			(0x20 + 4 * (n))
#define   CSI2_DI_CTRL_VC_INTERLEAVE	BIT(0)
#define   CSI2_DI_CTRL_DT_INTERLEAVE	GENMASK(5, 4)
#define   CSI2_DI_CTRL_VC		GENMASK(12, 8)
#define   CSI2_DI_CTRL_DT		GENMASK(21, 16)
#define CSI2_CH_CTRL(n)			(0x60 + 4 * (n))
#define   CSI2_CH_CTRL_S0		BIT(8)

#define SENINF_MUX0_CTRL		0x0d00
#define   SENINF_MUX_EN			BIT(0)
#define   SENINF_MUX_IRQ_SW_RST		BIT(1)
#define   SENINF_MUX_SW_RST		BIT(2)
#define SENINF_MUX0_CTRL1		0x0d04
#define   SENINF_MUX_SRC		GENMASK(3, 0)
#define   SENINF_MUX_SRC_MIPI		8
#define   SENINF_MUX_PIX_MODE		GENMASK(9, 8)
#define SENINF_MUX0_OPT			0x0d08
#define   SENINF_MUX_OPT_POL		GENMASK(17, 16)

/* Writes the stream to memory */
#define CAMSV_MODULE_EN			0x0010
#define   CAMSV_MODULE_TG_EN		BIT(0)
#define   CAMSV_MODULE_PAK_EN		BIT(2)
#define   CAMSV_MODULE_PAK_16BIT	BIT(3)
#define   CAMSV_MODULE_IMGO_EN		BIT(4)
#define   CAMSV_MODULE_DB_EN		BIT(30)
#define CAMSV_FMT_SEL			0x0014
#define   CAMSV_FMT_SEL_TG		GENMASK(4, 0)
#define   CAMSV_FMT_RAW10		1
#define CAMSV_INT_EN			0x0018
#define CAMSV_INT_STATUS		0x001c
#define   CAMSV_INT_TG_ERR		BIT(4)
#define   CAMSV_INT_TG_GRAB_ERR		BIT(5)
#define   CAMSV_INT_SOF			BIT(6)
#define   CAMSV_INT_SW_DONE		BIT(12)
#define   CAMSV_INT_IMGO_ERR		BIT(16)
#define   CAMSV_INT_IMGO_OVERRUN	BIT(17)
#define   CAMSV_INT_ERR			(CAMSV_INT_TG_ERR | \
					 CAMSV_INT_TG_GRAB_ERR | \
					 CAMSV_INT_IMGO_ERR | \
					 CAMSV_INT_IMGO_OVERRUN)
#define CAMSV_SW_CTL			0x0020
#define   CAMSV_SW_CTL_TRIG		BIT(0)
#define   CAMSV_SW_CTL_DMA_IDLE		BIT(1)
#define   CAMSV_SW_CTL_RST		BIT(2)
#define CAMSV_CLK_EN			0x0030
#define   CAMSV_CLK_EN_ALL		0x8005
#define CAMSV_PAK			0x004c
#define   CAMSV_PAK_MODE		GENMASK(4, 0)
#define   CAMSV_PAK_MODE_RAW10		9
#define   CAMSV_PAK_PIX_MODE		GENMASK(6, 5)
#define CAMSV_CROP			0x0058
#define   CAMSV_CROP_EN			BIT(7)
#define CAMSV_BIN			0x005c
#define   CAMSV_BIN_EN			BIT(0)
#define CAMSV_TG_SEN_MODE		0x0130
#define   CAMSV_TG_CMOS_EN		BIT(0)
#define   CAMSV_TG_2PIX			BIT(1)
#define   CAMSV_TG_4PIX			BIT(13)
#define   CAMSV_TG_TIMESTAMP_EN		BIT(16)
#define   CAMSV_TG_STAGGER_EN		GENMASK(18, 17)
#define CAMSV_TG_VF_CON			0x0134
#define   CAMSV_TG_VFDATA_EN		BIT(0)
#define   CAMSV_TG_SINGLE		BIT(1)
#define CAMSV_TG_GRAB_PXL		0x0138
#define CAMSV_TG_GRAB_LIN		0x013c
#define CAMSV_TG_PATH_CFG		0x01a4
#define CAMSV_DCM			0x02d0
#define   CAMSV_DCM_MASK		GENMASK(20, 16)
#define   CAMSV_DCM_ON			0x000e0000
#define CAMSV_DMA_RSV			0x0418
#define   CAMSV_DMA_RSV_LAST_ULTRA	0x61000000
#define CAMSV_IMGO_BASE_ADDR		0x0420
#define CAMSV_IMGO_OFFSET		0x0428
#define CAMSV_IMGO_XSIZE		0x0430
#define CAMSV_IMGO_YSIZE		0x0434
#define CAMSV_IMGO_STRIDE		0x0438
#define   CAMSV_IMGO_STRIDE_BUS_EN	BIT(27)
#define   CAMSV_IMGO_STRIDE_BUS_8B	(0x7 << 16)
#define CAMSV_IMGO_CON			0x043c
#define   CAMSV_IMGO_CON_FIFO		0x80000080
#define CAMSV_IMGO_CON2			0x0440
#define   CAMSV_IMGO_CON2_PRE_ULTRA	0x00400030
#define CAMSV_IMGO_CON3			0x0444
#define   CAMSV_IMGO_CON3_ULTRA		0x00200010
#define CAMSV_IMGO_CROP			0x0448
#define CAMSV_DMA_GCLK			0x07b0
#define CAMSV_DMA_GCLK2			0x07c4
#define CAMSV_DMA_EN			0x0800
#define   CAMSV_DMA_EN_IMGO		BIT(0)
#define CAMSV_FBC_CTL1			0x0a00

/* Multiplexers 0 to 2 belong to the image processor, 3 to the first CAMSV */
#define CAMSV_CAM_MUX			4

#define MT6877_CAM_PORTS		4
#define MT6877_CAM_CPHY_SETTLE		0x18
#define MT6877_CAM_DPHY_SETTLE		0x20

/* Four pixels per clock cycle */
#define MT6877_CAM_PIX_MODE		2

#define MT6877_CAM_MIN_WIDTH		64U
#define MT6877_CAM_MIN_HEIGHT		32U
#define MT6877_CAM_MAX_WIDTH		8192U
#define MT6877_CAM_MAX_HEIGHT		6144U
#define MT6877_CAM_DEF_WIDTH		4096U
#define MT6877_CAM_DEF_HEIGHT		3072U
#define MT6877_CAM_STRIDE_ALIGN		16

/* One sink for each port, in their order */
enum { CSI_PAD_SOURCE = MT6877_CAM_PORTS, CSI_NUM_PADS };

struct mt6877_cam_fmt {
	u32 fourcc;
	u32 code;
};

struct mt6877_cam_sensor {
	struct v4l2_async_connection asc;
	unsigned int port;
};

struct mt6877_cam_bus {
	bool cphy;
	unsigned int lanes;		/* or trios */
};

struct mt6877_cam_buf {
	struct vb2_v4l2_buffer vb;
	struct list_head list;
};

struct mt6877_cam {
	struct device *dev;
	void __iomem *seninf;
	void __iomem *phy;
	void __iomem *camsv;
	struct clk_bulk_data *clks;
	int num_clks;
	struct dev_pm_domain_list *pds;

	struct media_device mdev;
	struct v4l2_device v4l2_dev;
	struct v4l2_async_notifier notifier;

	struct v4l2_subdev csi;
	struct media_pad csi_pads[CSI_NUM_PADS];
	struct mt6877_cam_bus bus[MT6877_CAM_PORTS];
	unsigned int port;		/* in use */

	struct video_device vdev;
	struct media_pad vdev_pad;
	struct media_pipeline pipe;
	struct vb2_queue queue;
	struct mutex lock;		/* of the video device and its queue */
	struct v4l2_pix_format pix;

	spinlock_t buf_lock;		/* of the buffers and the sequence */
	struct list_head bufs;
	struct mt6877_cam_buf *cur;	/* being written */
	struct mt6877_cam_buf *next;	/* address is set */
	u32 sequence;
	u32 errors;
	bool bad;			/* the picture that comes in now */
};

/* The ten bits of a pixel are bits 13 to 4 of a 16-bit word in memory */
static const struct mt6877_cam_fmt mt6877_cam_fmts[] = {
	{ V4L2_PIX_FMT_SRGGB14, MEDIA_BUS_FMT_SRGGB10_1X10 },
	{ V4L2_PIX_FMT_SGRBG14, MEDIA_BUS_FMT_SGRBG10_1X10 },
	{ V4L2_PIX_FMT_SGBRG14, MEDIA_BUS_FMT_SGBRG10_1X10 },
	{ V4L2_PIX_FMT_SBGGR14, MEDIA_BUS_FMT_SBGGR10_1X10 },
};

static const struct mt6877_cam_fmt *mt6877_cam_fmt_by_fourcc(u32 fourcc)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(mt6877_cam_fmts); i++)
		if (mt6877_cam_fmts[i].fourcc == fourcc)
			return &mt6877_cam_fmts[i];

	return NULL;
}

static const struct mt6877_cam_fmt *mt6877_cam_fmt_by_code(u32 code)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(mt6877_cam_fmts); i++)
		if (mt6877_cam_fmts[i].code == code)
			return &mt6877_cam_fmts[i];

	return NULL;
}

static void mt6877_cam_rmw(void __iomem *reg, u32 mask, u32 val)
{
	writel((readl(reg) & ~mask) | val, reg);
}

/* Receiver */

static void mt6877_csi_phy_half_init(void __iomem *ana, bool cphy, bool clk)
{
	mt6877_cam_rmw(ana + PHY_ANA1, PHY_ANA1_MASK, PHY_ANA1_VREF);
	mt6877_cam_rmw(ana + PHY_ANA2, PHY_ANA2_MASK, PHY_ANA2_VREF);
	mt6877_cam_rmw(ana + PHY_ANA3, PHY_ANA_HSRT_MASK, PHY_ANA_HSRT);
	mt6877_cam_rmw(ana + PHY_ANA4, PHY_ANA_HSRT_MASK, PHY_ANA_HSRT);
	mt6877_cam_rmw(ana + PHY_ANA5, PHY_ANA5_EQ_MASK,
		       cphy ? PHY_ANA5_EQ_CPHY : PHY_ANA5_EQ_DPHY);
	mt6877_cam_rmw(ana + PHY_ANA6, PHY_ANA_CDR_MASK, PHY_ANA_CDR);
	mt6877_cam_rmw(ana + PHY_ANA7, PHY_ANA_CDR_MASK, PHY_ANA_CDR);
	mt6877_cam_rmw(ana + PHY_ANA9, PHY_ANA9_RESERVE,
		       FIELD_PREP(PHY_ANA9_RESERVE, 0x3003));
	mt6877_cam_rmw(ana + PHY_ANA_SETTING, PHY_ANA_SETTING_RST_MODE,
		       FIELD_PREP(PHY_ANA_SETTING_RST_MODE, 2));
	mt6877_cam_rmw(ana + PHY_ANA0, PHY_ANA0_CDR_FIRST_EDGE_EN |
		       PHY_ANA0_CPHY_EN | PHY_ANA0_DPHY_CKSEL |
		       PHY_ANA0_DPHY_CKMODE,
		       cphy ? PHY_ANA0_CPHY_EN : PHY_ANA0_DPHY_CKSEL |
		       (clk ? PHY_ANA0_DPHY_CKMODE_L2 : 0));
}

static void mt6877_csi_phy_half_off(void __iomem *ana)
{
	mt6877_cam_rmw(ana + PHY_ANA8, PHY_ANA8_EQ_OS_CAL_EN, 0);
	mt6877_cam_rmw(ana + PHY_ANA0, PHY_ANA0_BG_LPF_EN, 0);
	mt6877_cam_rmw(ana + PHY_ANA0, PHY_ANA0_BG_CORE_EN, 0);
}

static void mt6877_csi_phy_half_on(void __iomem *ana)
{
	mt6877_csi_phy_half_off(ana);
	fsleep(200);
	mt6877_cam_rmw(ana + PHY_ANA0, 0, PHY_ANA0_BG_CORE_EN);
	fsleep(30);
	mt6877_cam_rmw(ana + PHY_ANA0, 0, PHY_ANA0_BG_LPF_EN);
	fsleep(30);
	mt6877_cam_rmw(ana + PHY_ANA8, 0, PHY_ANA8_EQ_OS_CAL_EN);
	fsleep(200);
}

static void mt6877_csi_phy_on(struct mt6877_cam *cam)
{
	void __iomem *dphy = cam->phy + PHY_DPHY(cam->port);
	void __iomem *cphy = cam->phy + PHY_CPHY(cam->port);
	const struct mt6877_cam_bus *bus = &cam->bus[cam->port];
	u32 data_hs;
	int i;

	/* The clock lane, if there is one, is in the first half */
	for (i = 0; i < 2; i++)
		mt6877_csi_phy_half_init(cam->phy + PHY_HALF(cam->port, i),
					 bus->cphy, !i);

	/* The trail bit is for less than 800 Mbit/s on a lane */
	if (bus->cphy)
		data_hs = FIELD_PREP(PHY_HS_SETTLE, MT6877_CAM_CPHY_SETTLE);
	else
		data_hs = FIELD_PREP(PHY_HS_SETTLE, MT6877_CAM_DPHY_SETTLE) |
			  PHY_HS_TRAIL_EN;
	data_hs |= FIELD_PREP(PHY_HS_TRAIL, 0x18) | FIELD_PREP(PHY_HS_PREPARE, 2);

	for (i = 0; i < 2; i++)
		mt6877_cam_rmw(dphy + PHY_DPHY_CLK_HS(i), PHY_HS_SETTLE, 0);
	for (i = 0; i < 4; i++)
		mt6877_cam_rmw(dphy + PHY_DPHY_DATA_HS(i), PHY_HS_TRAIL_EN |
			       PHY_HS_SETTLE | PHY_HS_TRAIL | PHY_HS_PREPARE,
			       data_hs);

	mt6877_cam_rmw(cphy + PHY_CPHY_DETECT_POST, 0,
		       PHY_CPHY_DATA_VALID_POST_EN);

	for (i = 0; i < 2; i++)
		mt6877_csi_phy_half_on(cam->phy + PHY_HALF(cam->port, i));

	if (bus->cphy) {
		mt6877_cam_rmw(cphy + PHY_CPHY_CTRL, PHY_CPHY_TRIO_EN,
			       GENMASK(bus->lanes - 1, 0));
	} else {
		mt6877_cam_rmw(dphy + PHY_DPHY_LANE_SEL, PHY_DPHY_LANE_SEL_MASK,
			       PHY_DPHY_LANE_SEL_4D1C);
		mt6877_cam_rmw(dphy + PHY_DPHY_LANE_EN,
			       PHY_DPHY_DATA_EN | PHY_DPHY_CLK_EN,
			       PHY_DPHY_DATA_EN | PHY_DPHY_CLK0_EN);
	}
}

static void mt6877_csi_on(struct mt6877_cam *cam)
{
	/* Lengths of the packet header, for one trio and more */
	static const u8 header_len[] = { 1, 2, 4, 5 };
	const struct mt6877_cam_bus *bus = &cam->bus[cam->port];
	unsigned int n = cam->port * 2, i;
	void __iomem *base = cam->seninf;
	void __iomem *csi2 = base + SENINF_CSI2(n);

	writel(0, base + SENINF_CAM_MUX_EN);
	mt6877_cam_rmw(base + SENINF_MUX0_CTRL, SENINF_MUX_EN, 0);

	mt6877_cam_rmw(base + SENINF_CSI_CTRL(n), 0, SENINF_CSI_CTRL_SW_RST);
	udelay(1);
	mt6877_cam_rmw(base + SENINF_CSI_CTRL(n), SENINF_CSI_CTRL_SW_RST, 0);

	/* One stream, all else the sensor sends is dropped */
	for (i = 0; i < 8; i++)
		writel(0, csi2 + CSI2_DI_CTRL(i));
	for (i = 1; i < 4; i++)
		writel(0, csi2 + CSI2_CH_CTRL(i));
	writel(FIELD_PREP(CSI2_DI_CTRL_DT, 0x2b) |
	       FIELD_PREP(CSI2_DI_CTRL_DT_INTERLEAVE, 1) |
	       CSI2_DI_CTRL_VC_INTERLEAVE, csi2 + CSI2_DI_CTRL(0));
	writel(CSI2_CH_CTRL_S0, csi2 + CSI2_CH_CTRL(0));

	writel(0, csi2 + CSI2_EN);
	mt6877_cam_rmw(csi2 + CSI2_RESYNC_MERGE, 0,
		       CSI2_RESYNC_MERGE_CYCLE_CNT);
	writel(GENMASK(bus->lanes - 1, 0), csi2 + CSI2_EN);
	mt6877_cam_rmw(csi2 + CSI2_OPT, CSI2_OPT_CPHY_SEL,
		       bus->cphy ? CSI2_OPT_CPHY_SEL : 0);
	mt6877_cam_rmw(csi2 + CSI2_HDR_MODE, CSI2_HDR_MODE_MODE |
		       CSI2_HDR_MODE_LEN, !bus->cphy ? 0 :
		       FIELD_PREP(CSI2_HDR_MODE_MODE, 2) |
		       FIELD_PREP(CSI2_HDR_MODE_LEN, header_len[bus->lanes - 1]));

	mt6877_cam_rmw(base + SENINF_CSI_CTRL(n), 0, SENINF_CSI_CTRL_EN);
	mt6877_cam_rmw(base + SENINF_CTRL(n), 0, SENINF_CTRL_EN);
	mt6877_cam_rmw(base + SENINF_TOP_PHY_CTRL(cam->port),
		       SENINF_TOP_PHY_MODE | SENINF_TOP_PHY_DPHY_EN |
		       SENINF_TOP_PHY_CPHY_EN,
		       bus->cphy ? SENINF_TOP_PHY_CPHY_EN : SENINF_TOP_PHY_DPHY_EN);

	mt6877_csi_phy_on(cam);

	mt6877_cam_rmw(base + SENINF_MUX0_CTRL, 0, SENINF_MUX_EN);
	mt6877_cam_rmw(base + SENINF_MUX0_CTRL1,
		       SENINF_MUX_SRC | SENINF_MUX_PIX_MODE,
		       FIELD_PREP(SENINF_MUX_SRC, SENINF_MUX_SRC_MIPI) |
		       FIELD_PREP(SENINF_MUX_PIX_MODE, MT6877_CAM_PIX_MODE));
	mt6877_cam_rmw(base + SENINF_MUX0_OPT, SENINF_MUX_OPT_POL, 0);
	mt6877_cam_rmw(base + SENINF_MUX0_CTRL, 0,
		       SENINF_MUX_IRQ_SW_RST | SENINF_MUX_SW_RST);
	mt6877_cam_rmw(base + SENINF_MUX0_CTRL,
		       SENINF_MUX_IRQ_SW_RST | SENINF_MUX_SW_RST, 0);
	mt6877_cam_rmw(base + SENINF_TOP_MUX_CTRL0, SENINF_TOP_MUX0_SRC,
		       FIELD_PREP(SENINF_TOP_MUX0_SRC, n));

	writel(0, base + SENINF_CAM_MUX_OPT(CAMSV_CAM_MUX));
	mt6877_cam_rmw(base + SENINF_CAM_MUX_SRC(CAMSV_CAM_MUX),
		       SENINF_CAM_MUX_SRC_MASK(CAMSV_CAM_MUX), 0);
	mt6877_cam_rmw(base + SENINF_CAM_MUX_CHK(CAMSV_CAM_MUX),
		       SENINF_CAM_MUX_CHK_PIX_MODE,
		       FIELD_PREP(SENINF_CAM_MUX_CHK_PIX_MODE,
				  MT6877_CAM_PIX_MODE));
	writel(BIT(CAMSV_CAM_MUX), base + SENINF_CAM_MUX_EN);
	writel(3 << (2 * CAMSV_CAM_MUX), base + SENINF_CAM_MUX_IRQ_STATUS);
}

static void mt6877_csi_off(struct mt6877_cam *cam)
{
	unsigned int i;

	writel(0, cam->seninf + SENINF_CAM_MUX_EN);
	mt6877_cam_rmw(cam->seninf + SENINF_MUX0_CTRL, SENINF_MUX_EN, 0);
	writel(0, cam->seninf + SENINF_CSI2(cam->port * 2) + CSI2_EN);
	for (i = 0; i < 2; i++)
		mt6877_csi_phy_half_off(cam->phy + PHY_HALF(cam->port, i));
}

static inline struct mt6877_cam *csi_to_cam(struct v4l2_subdev *sd)
{
	return container_of(sd, struct mt6877_cam, csi);
}

/* The sensor whose link is enabled */
static struct media_pad *mt6877_csi_sensor(struct mt6877_cam *cam,
					   unsigned int *port)
{
	struct media_pad *remote;

	for (*port = 0; *port < MT6877_CAM_PORTS; (*port)++) {
		remote = media_pad_remote_pad_first(&cam->csi_pads[*port]);
		if (remote)
			return remote;
	}

	return NULL;
}

static int mt6877_csi_enable_streams(struct v4l2_subdev *sd,
				     struct v4l2_subdev_state *state, u32 pad,
				     u64 streams_mask)
{
	struct mt6877_cam *cam = csi_to_cam(sd);
	const struct v4l2_mbus_framefmt *in, *out;
	struct media_pad *remote;
	int ret;

	remote = mt6877_csi_sensor(cam, &cam->port);
	if (!remote)
		return -ENOLINK;

	in = v4l2_subdev_state_get_format(state, cam->port);
	out = v4l2_subdev_state_get_format(state, CSI_PAD_SOURCE);
	if (in->width != out->width || in->height != out->height ||
	    in->code != out->code)
		return -EPIPE;

	mt6877_csi_on(cam);

	ret = v4l2_subdev_enable_streams(media_entity_to_v4l2_subdev(remote->entity),
					 remote->index, BIT(0));
	if (ret)
		mt6877_csi_off(cam);

	return ret;
}

static int mt6877_csi_disable_streams(struct v4l2_subdev *sd,
				      struct v4l2_subdev_state *state, u32 pad,
				      u64 streams_mask)
{
	struct mt6877_cam *cam = csi_to_cam(sd);
	struct media_pad *remote;

	remote = media_pad_remote_pad_first(&cam->csi_pads[cam->port]);
	if (remote)
		v4l2_subdev_disable_streams(media_entity_to_v4l2_subdev(remote->entity),
					    remote->index, BIT(0));
	mt6877_csi_off(cam);

	return 0;
}

static int mt6877_csi_enum_mbus_code(struct v4l2_subdev *sd,
				     struct v4l2_subdev_state *state,
				     struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->pad == CSI_PAD_SOURCE) {
		if (code->index)
			return -EINVAL;
		code->code = v4l2_subdev_state_get_format(state, CSI_PAD_SOURCE)->code;
		return 0;
	}

	if (code->index >= ARRAY_SIZE(mt6877_cam_fmts))
		return -EINVAL;
	code->code = mt6877_cam_fmts[code->index].code;

	return 0;
}

static int mt6877_csi_set_fmt(struct v4l2_subdev *sd,
			      const struct v4l2_subdev_client_info *ci,
			      struct v4l2_subdev_state *state,
			      struct v4l2_subdev_format *format)
{
	struct v4l2_mbus_framefmt *fmt = &format->format;

	/* What goes in last comes out */
	if (format->pad == CSI_PAD_SOURCE)
		return v4l2_subdev_get_fmt(sd, state, format);

	if (format->which == V4L2_SUBDEV_FORMAT_ACTIVE &&
	    v4l2_subdev_is_streaming(sd))
		return -EBUSY;

	if (!mt6877_cam_fmt_by_code(fmt->code))
		fmt->code = mt6877_cam_fmts[0].code;
	v4l_bound_align_image(&fmt->width, MT6877_CAM_MIN_WIDTH,
			      MT6877_CAM_MAX_WIDTH, 3, &fmt->height,
			      MT6877_CAM_MIN_HEIGHT, MT6877_CAM_MAX_HEIGHT, 1,
			      0);
	fmt->field = V4L2_FIELD_NONE;

	*v4l2_subdev_state_get_format(state, format->pad) = *fmt;
	*v4l2_subdev_state_get_format(state, CSI_PAD_SOURCE) = *fmt;

	return 0;
}

static int mt6877_csi_init_state(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state)
{
	struct v4l2_subdev_format format = {
		.which = V4L2_SUBDEV_FORMAT_TRY,
		.format = {
			.width = MT6877_CAM_DEF_WIDTH,
			.height = MT6877_CAM_DEF_HEIGHT,
			.code = MEDIA_BUS_FMT_SRGGB10_1X10,
			.colorspace = V4L2_COLORSPACE_RAW,
			.ycbcr_enc = V4L2_YCBCR_ENC_601,
			.quantization = V4L2_QUANTIZATION_FULL_RANGE,
			.xfer_func = V4L2_XFER_FUNC_NONE,
		},
	};

	for (format.pad = 0; format.pad < MT6877_CAM_PORTS; format.pad++)
		mt6877_csi_set_fmt(sd, NULL, state, &format);

	return 0;
}

static const struct v4l2_subdev_video_ops mt6877_csi_video_ops = {
	.s_stream = v4l2_subdev_s_stream_helper,
};

static const struct v4l2_subdev_pad_ops mt6877_csi_pad_ops = {
	.enum_mbus_code = mt6877_csi_enum_mbus_code,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = mt6877_csi_set_fmt,
	.link_validate = v4l2_subdev_link_validate_default,
	.enable_streams = mt6877_csi_enable_streams,
	.disable_streams = mt6877_csi_disable_streams,
};

static const struct v4l2_subdev_ops mt6877_csi_ops = {
	.video = &mt6877_csi_video_ops,
	.pad = &mt6877_csi_pad_ops,
};

static const struct v4l2_subdev_internal_ops mt6877_csi_internal_ops = {
	.init_state = mt6877_csi_init_state,
};

/* There is one writer, so only one sensor at a time */
static int mt6877_csi_link_setup(struct media_entity *entity,
				 const struct media_pad *local,
				 const struct media_pad *remote, u32 flags)
{
	struct mt6877_cam *cam = csi_to_cam(media_entity_to_v4l2_subdev(entity));
	unsigned int port;

	if (local->index == CSI_PAD_SOURCE || !(flags & MEDIA_LNK_FL_ENABLED))
		return 0;

	return mt6877_csi_sensor(cam, &port) && port != local->index ? -EBUSY : 0;
}

static const struct media_entity_operations mt6877_csi_entity_ops = {
	.get_fwnode_pad = v4l2_subdev_get_fwnode_pad_1_to_1,
	.link_setup = mt6877_csi_link_setup,
	.link_validate = v4l2_subdev_link_validate,
};

/* Picture writer */

static void mt6877_camsv_set_buf(struct mt6877_cam *cam,
				 struct mt6877_cam_buf *buf)
{
	/* The port of the IOMMU adds the upper two bits */
	writel(lower_32_bits(vb2_dma_contig_plane_dma_addr(&buf->vb.vb2_buf, 0)),
	       cam->camsv + CAMSV_IMGO_BASE_ADDR);
}

static struct mt6877_cam_buf *mt6877_cam_take_buf(struct mt6877_cam *cam)
{
	struct mt6877_cam_buf *buf;

	buf = list_first_entry_or_null(&cam->bufs, struct mt6877_cam_buf, list);
	if (buf)
		list_del(&buf->list);

	return buf;
}

static int mt6877_camsv_reset(struct mt6877_cam *cam)
{
	void __iomem *base = cam->camsv;
	u32 val;
	int ret;

	writel(0, base + CAMSV_SW_CTL);
	writel(CAMSV_SW_CTL_TRIG, base + CAMSV_SW_CTL);
	ret = readl_poll_timeout(base + CAMSV_SW_CTL, val,
				 val & CAMSV_SW_CTL_DMA_IDLE, 10, 10000);
	writel(CAMSV_SW_CTL_RST, base + CAMSV_SW_CTL);
	writel(0, base + CAMSV_SW_CTL);

	return ret;
}

static int mt6877_camsv_on(struct mt6877_cam *cam)
{
	void __iomem *base = cam->camsv;
	int ret;

	ret = mt6877_camsv_reset(cam);
	if (ret) {
		dev_err(cam->dev, "the picture writer does not stop\n");
		return ret;
	}

	writel(CAMSV_MODULE_DB_EN | CAMSV_MODULE_TG_EN | CAMSV_MODULE_PAK_EN |
	       CAMSV_MODULE_PAK_16BIT | CAMSV_MODULE_IMGO_EN,
	       base + CAMSV_MODULE_EN);
	mt6877_cam_rmw(base + CAMSV_FMT_SEL, CAMSV_FMT_SEL_TG, CAMSV_FMT_RAW10);
	writel(FIELD_PREP(CAMSV_PAK_MODE, CAMSV_PAK_MODE_RAW10) |
	       FIELD_PREP(CAMSV_PAK_PIX_MODE, MT6877_CAM_PIX_MODE),
	       base + CAMSV_PAK);
	mt6877_cam_rmw(base + CAMSV_CROP, CAMSV_CROP_EN, 0);
	mt6877_cam_rmw(base + CAMSV_BIN, CAMSV_BIN_EN, 0);
	mt6877_cam_rmw(base + CAMSV_DCM, CAMSV_DCM_MASK, CAMSV_DCM_ON);

	/* Memory. The driver keeps count of the buffers, not the hardware */
	writel(0, base + CAMSV_FBC_CTL1);
	mt6877_cam_rmw(base + CAMSV_DMA_GCLK, BIT(31), 0);
	writel(~0, base + CAMSV_DMA_GCLK2);
	mt6877_cam_rmw(base + CAMSV_DMA_RSV, 0, CAMSV_DMA_RSV_LAST_ULTRA);
	writel(0, base + CAMSV_IMGO_OFFSET);
	writel(cam->pix.width * 2 - 1, base + CAMSV_IMGO_XSIZE);
	writel(cam->pix.height - 1, base + CAMSV_IMGO_YSIZE);
	writel(CAMSV_IMGO_STRIDE_BUS_EN | CAMSV_IMGO_STRIDE_BUS_8B |
	       cam->pix.bytesperline, base + CAMSV_IMGO_STRIDE);
	writel(CAMSV_IMGO_CON_FIFO, base + CAMSV_IMGO_CON);
	writel(CAMSV_IMGO_CON2_PRE_ULTRA, base + CAMSV_IMGO_CON2);
	writel(CAMSV_IMGO_CON3_ULTRA, base + CAMSV_IMGO_CON3);
	writel(0, base + CAMSV_IMGO_CROP);

	scoped_guard(spinlock_irq, &cam->buf_lock) {
		cam->sequence = 0;
		cam->errors = 0;
		cam->cur = NULL;
		cam->next = mt6877_cam_take_buf(cam);
		mt6877_camsv_set_buf(cam, cam->next);
	}

	/* The part of the picture to take: all of it */
	writel(cam->pix.width << 16, base + CAMSV_TG_GRAB_PXL);
	writel(cam->pix.height << 16, base + CAMSV_TG_GRAB_LIN);
	writel(0, base + CAMSV_TG_PATH_CFG);
	mt6877_cam_rmw(base + CAMSV_TG_SEN_MODE, CAMSV_TG_2PIX |
		       CAMSV_TG_4PIX | CAMSV_TG_STAGGER_EN,
		       CAMSV_TG_4PIX | CAMSV_TG_TIMESTAMP_EN |
		       CAMSV_TG_CMOS_EN);
	mt6877_cam_rmw(base + CAMSV_CLK_EN, 0, CAMSV_CLK_EN_ALL);

	/* Apply all of the above now, and then with each frame */
	mt6877_cam_rmw(base + CAMSV_MODULE_EN, CAMSV_MODULE_DB_EN, 0);
	mt6877_cam_rmw(base + CAMSV_MODULE_EN, 0, CAMSV_MODULE_DB_EN);

	writel(CAMSV_DMA_EN_IMGO, base + CAMSV_DMA_EN);

	readl(base + CAMSV_INT_STATUS);
	writel(CAMSV_INT_SOF | CAMSV_INT_SW_DONE | CAMSV_INT_ERR,
	       base + CAMSV_INT_EN);
	mt6877_cam_rmw(base + CAMSV_TG_VF_CON, CAMSV_TG_SINGLE,
		       CAMSV_TG_VFDATA_EN);

	return 0;
}

static void mt6877_camsv_off(struct mt6877_cam *cam)
{
	void __iomem *base = cam->camsv;

	writel(0, base + CAMSV_INT_EN);
	readl(base + CAMSV_INT_STATUS);
	mt6877_cam_rmw(base + CAMSV_TG_VF_CON, CAMSV_TG_VFDATA_EN, 0);
	mt6877_cam_rmw(base + CAMSV_TG_SEN_MODE, CAMSV_TG_CMOS_EN, 0);
	if (mt6877_camsv_reset(cam))
		dev_err(cam->dev, "the picture writer does not stop\n");
	writel(0, base + CAMSV_DMA_EN);
	writel(0, base + CAMSV_MODULE_EN);
}

static irqreturn_t mt6877_camsv_irq(int irq, void *data)
{
	struct mt6877_cam *cam = data;
	struct mt6877_cam_buf *done = NULL;
	u32 status;

	if (!pm_runtime_get_if_active(cam->dev))
		return IRQ_NONE;

	status = readl(cam->camsv + CAMSV_INT_STATUS);
	pm_runtime_put(cam->dev);
	if (!status)
		return IRQ_NONE;

	if (status & CAMSV_INT_ERR) {
		cam->errors++;
		cam->bad = true;
		dev_dbg_ratelimited(cam->dev, "error in a picture: %#x\n",
				    status);
	}

	guard(spinlock)(&cam->buf_lock);

	if (status & CAMSV_INT_SW_DONE && cam->cur) {
		/* Without another buffer this one gets the next picture too */
		if (cam->next != cam->cur) {
			done = cam->cur;
			done->vb.sequence = cam->sequence;
			done->vb.field = V4L2_FIELD_NONE;
			done->vb.vb2_buf.timestamp = ktime_get_ns();
			vb2_buffer_done(&done->vb.vb2_buf,
					cam->bad ? VB2_BUF_STATE_ERROR :
						   VB2_BUF_STATE_DONE);
		}
		cam->bad = false;
		cam->cur = NULL;
		cam->sequence++;
	}

	/* The address counts from here on, the following one can be set */
	if (status & CAMSV_INT_SOF) {
		struct mt6877_cam_buf *buf = mt6877_cam_take_buf(cam);

		cam->cur = cam->next;
		if (buf) {
			cam->next = buf;
			mt6877_camsv_set_buf(cam, buf);
		}
	}

	return IRQ_HANDLED;
}

static int mt6877_cam_queue_setup(struct vb2_queue *q, unsigned int *num_bufs,
				  unsigned int *num_planes,
				  unsigned int sizes[],
				  struct device *alloc_devs[])
{
	struct mt6877_cam *cam = vb2_get_drv_priv(q);

	if (*num_planes)
		return sizes[0] < cam->pix.sizeimage ? -EINVAL : 0;

	*num_planes = 1;
	sizes[0] = cam->pix.sizeimage;

	return 0;
}

static int mt6877_cam_buf_prepare(struct vb2_buffer *vb)
{
	struct mt6877_cam *cam = vb2_get_drv_priv(vb->vb2_queue);

	if (vb2_plane_size(vb, 0) < cam->pix.sizeimage)
		return -EINVAL;
	vb2_set_plane_payload(vb, 0, cam->pix.sizeimage);

	return 0;
}

static void mt6877_cam_buf_queue(struct vb2_buffer *vb)
{
	struct mt6877_cam *cam = vb2_get_drv_priv(vb->vb2_queue);
	struct mt6877_cam_buf *buf =
		container_of(to_vb2_v4l2_buffer(vb), struct mt6877_cam_buf, vb);

	guard(spinlock_irqsave)(&cam->buf_lock);
	list_add_tail(&buf->list, &cam->bufs);
}

static void mt6877_cam_return_bufs(struct mt6877_cam *cam,
				   enum vb2_buffer_state state)
{
	struct mt6877_cam_buf *buf;

	guard(spinlock_irq)(&cam->buf_lock);

	if (cam->cur && cam->cur != cam->next)
		vb2_buffer_done(&cam->cur->vb.vb2_buf, state);
	if (cam->next)
		vb2_buffer_done(&cam->next->vb.vb2_buf, state);
	cam->cur = NULL;
	cam->next = NULL;
	while ((buf = mt6877_cam_take_buf(cam)))
		vb2_buffer_done(&buf->vb.vb2_buf, state);
}

static int mt6877_cam_start_streaming(struct vb2_queue *q, unsigned int count)
{
	struct mt6877_cam *cam = vb2_get_drv_priv(q);
	int ret;

	ret = video_device_pipeline_start(&cam->vdev, &cam->pipe);
	if (ret)
		goto err_bufs;

	ret = pm_runtime_resume_and_get(cam->dev);
	if (ret)
		goto err_pipeline;

	ret = mt6877_camsv_on(cam);
	if (ret)
		goto err_pm;

	ret = v4l2_subdev_enable_streams(&cam->csi, CSI_PAD_SOURCE, BIT(0));
	if (ret)
		goto err_camsv;

	return 0;

err_camsv:
	mt6877_camsv_off(cam);
err_pm:
	pm_runtime_put(cam->dev);
err_pipeline:
	video_device_pipeline_stop(&cam->vdev);
err_bufs:
	mt6877_cam_return_bufs(cam, VB2_BUF_STATE_QUEUED);
	return ret;
}

static void mt6877_cam_stop_streaming(struct vb2_queue *q)
{
	struct mt6877_cam *cam = vb2_get_drv_priv(q);

	v4l2_subdev_disable_streams(&cam->csi, CSI_PAD_SOURCE, BIT(0));
	mt6877_camsv_off(cam);
	pm_runtime_put(cam->dev);
	video_device_pipeline_stop(&cam->vdev);
	mt6877_cam_return_bufs(cam, VB2_BUF_STATE_ERROR);
}

static const struct vb2_ops mt6877_cam_vb2_ops = {
	.queue_setup = mt6877_cam_queue_setup,
	.buf_prepare = mt6877_cam_buf_prepare,
	.buf_queue = mt6877_cam_buf_queue,
	.start_streaming = mt6877_cam_start_streaming,
	.stop_streaming = mt6877_cam_stop_streaming,
};

static int mt6877_cam_querycap(struct file *file, void *priv,
			       struct v4l2_capability *cap)
{
	strscpy(cap->driver, KBUILD_MODNAME, sizeof(cap->driver));
	strscpy(cap->card, "MT6877 camera", sizeof(cap->card));

	return 0;
}

static int mt6877_cam_enum_fmt(struct file *file, void *priv,
			       struct v4l2_fmtdesc *f)
{
	unsigned int i, n = f->index;

	for (i = 0; i < ARRAY_SIZE(mt6877_cam_fmts); i++) {
		if (f->mbus_code && f->mbus_code != mt6877_cam_fmts[i].code)
			continue;
		if (!n--) {
			f->pixelformat = mt6877_cam_fmts[i].fourcc;
			return 0;
		}
	}

	return -EINVAL;
}

static int mt6877_cam_enum_framesizes(struct file *file, void *priv,
				      struct v4l2_frmsizeenum *s)
{
	if (s->index || !mt6877_cam_fmt_by_fourcc(s->pixel_format))
		return -EINVAL;

	s->type = V4L2_FRMSIZE_TYPE_STEPWISE;
	s->stepwise.min_width = MT6877_CAM_MIN_WIDTH;
	s->stepwise.max_width = MT6877_CAM_MAX_WIDTH;
	s->stepwise.step_width = 8;
	s->stepwise.min_height = MT6877_CAM_MIN_HEIGHT;
	s->stepwise.max_height = MT6877_CAM_MAX_HEIGHT;
	s->stepwise.step_height = 2;

	return 0;
}

static int mt6877_cam_g_fmt(struct file *file, void *priv,
			    struct v4l2_format *f)
{
	struct mt6877_cam *cam = video_drvdata(file);

	f->fmt.pix = cam->pix;

	return 0;
}

static int mt6877_cam_try_fmt(struct file *file, void *priv,
			      struct v4l2_format *f)
{
	struct v4l2_pix_format *pix = &f->fmt.pix;
	u32 stride;

	if (!mt6877_cam_fmt_by_fourcc(pix->pixelformat))
		pix->pixelformat = mt6877_cam_fmts[0].fourcc;

	v4l_bound_align_image(&pix->width, MT6877_CAM_MIN_WIDTH,
			      MT6877_CAM_MAX_WIDTH, 3, &pix->height,
			      MT6877_CAM_MIN_HEIGHT, MT6877_CAM_MAX_HEIGHT, 1,
			      0);
	stride = clamp(pix->bytesperline, pix->width * 2,
		       MT6877_CAM_MAX_WIDTH * 2);
	pix->bytesperline = ALIGN(stride, MT6877_CAM_STRIDE_ALIGN);
	pix->sizeimage = pix->bytesperline * pix->height;
	pix->field = V4L2_FIELD_NONE;
	pix->colorspace = V4L2_COLORSPACE_RAW;
	pix->ycbcr_enc = V4L2_YCBCR_ENC_601;
	pix->quantization = V4L2_QUANTIZATION_FULL_RANGE;
	pix->xfer_func = V4L2_XFER_FUNC_NONE;

	return 0;
}

static int mt6877_cam_s_fmt(struct file *file, void *priv,
			    struct v4l2_format *f)
{
	struct mt6877_cam *cam = video_drvdata(file);

	if (vb2_is_busy(&cam->queue))
		return -EBUSY;

	mt6877_cam_try_fmt(file, priv, f);
	cam->pix = f->fmt.pix;

	return 0;
}

static const struct v4l2_ioctl_ops mt6877_cam_ioctl_ops = {
	.vidioc_querycap = mt6877_cam_querycap,
	.vidioc_enum_fmt_vid_cap = mt6877_cam_enum_fmt,
	.vidioc_enum_framesizes = mt6877_cam_enum_framesizes,
	.vidioc_g_fmt_vid_cap = mt6877_cam_g_fmt,
	.vidioc_try_fmt_vid_cap = mt6877_cam_try_fmt,
	.vidioc_s_fmt_vid_cap = mt6877_cam_s_fmt,
	.vidioc_reqbufs = vb2_ioctl_reqbufs,
	.vidioc_create_bufs = vb2_ioctl_create_bufs,
	.vidioc_prepare_buf = vb2_ioctl_prepare_buf,
	.vidioc_querybuf = vb2_ioctl_querybuf,
	.vidioc_qbuf = vb2_ioctl_qbuf,
	.vidioc_dqbuf = vb2_ioctl_dqbuf,
	.vidioc_expbuf = vb2_ioctl_expbuf,
	.vidioc_streamon = vb2_ioctl_streamon,
	.vidioc_streamoff = vb2_ioctl_streamoff,
};

static const struct v4l2_file_operations mt6877_cam_fops = {
	.owner = THIS_MODULE,
	.open = v4l2_fh_open,
	.release = vb2_fop_release,
	.poll = vb2_fop_poll,
	.mmap = vb2_fop_mmap,
	.unlocked_ioctl = video_ioctl2,
};

static int mt6877_cam_link_validate(struct media_link *link)
{
	struct video_device *vdev =
		media_entity_to_video_device(link->sink->entity);
	struct mt6877_cam *cam = video_get_drvdata(vdev);
	const struct v4l2_mbus_framefmt *fmt;
	struct v4l2_subdev_state *state;
	int ret = 0;

	state = v4l2_subdev_lock_and_get_active_state(&cam->csi);
	fmt = v4l2_subdev_state_get_format(state, CSI_PAD_SOURCE);
	if (fmt->width != cam->pix.width || fmt->height != cam->pix.height ||
	    fmt->code != mt6877_cam_fmt_by_fourcc(cam->pix.pixelformat)->code)
		ret = -EPIPE;
	v4l2_subdev_unlock_state(state);

	return ret;
}

static const struct media_entity_operations mt6877_cam_vdev_entity_ops = {
	.link_validate = mt6877_cam_link_validate,
};

/* Set up */

static int mt6877_cam_bound(struct v4l2_async_notifier *notifier,
			    struct v4l2_subdev *sd,
			    struct v4l2_async_connection *asc)
{
	struct mt6877_cam *cam =
		container_of(notifier, struct mt6877_cam, notifier);
	struct mt6877_cam_sensor *sensor =
		container_of(asc, struct mt6877_cam_sensor, asc);
	int ret;

	ret = v4l2_create_fwnode_links_to_pad(sd, &cam->csi_pads[sensor->port], 0);
	if (ret)
		return ret;

	/* Not all phones have all sensors, so do not wait for the others */
	return v4l2_device_register_subdev_nodes(&cam->v4l2_dev);
}

static const struct v4l2_async_notifier_operations mt6877_cam_notifier_ops = {
	.bound = mt6877_cam_bound,
};

static int mt6877_cam_parse_sensors(struct mt6877_cam *cam)
{
	struct mt6877_cam_sensor *sensor;
	struct fwnode_handle *ep;
	int ret;

	fwnode_graph_for_each_endpoint(dev_fwnode(cam->dev), ep) {
		struct v4l2_fwnode_endpoint vep = {};
		unsigned int lanes, port;

		ret = v4l2_fwnode_endpoint_parse(ep, &vep);
		if (ret)
			goto err;

		port = vep.base.port;
		lanes = vep.bus.mipi_csi2.num_data_lanes;
		if (port >= MT6877_CAM_PORTS || !lanes || lanes > 4 ||
		    (vep.bus_type != V4L2_MBUS_CSI2_CPHY &&
		     vep.bus_type != V4L2_MBUS_CSI2_DPHY)) {
			ret = -EINVAL;
			goto err;
		}
		cam->bus[port].cphy = vep.bus_type == V4L2_MBUS_CSI2_CPHY;
		cam->bus[port].lanes = lanes;

		sensor = v4l2_async_nf_add_fwnode_remote(&cam->notifier, ep,
							 struct mt6877_cam_sensor);
		if (IS_ERR(sensor)) {
			ret = PTR_ERR(sensor);
			goto err;
		}
		sensor->port = port;
	}

	return 0;

err:
	fwnode_handle_put(ep);
	return dev_err_probe(cam->dev, ret, "bad sensor endpoint\n");
}

static int mt6877_cam_init_csi(struct mt6877_cam *cam)
{
	struct v4l2_subdev *sd = &cam->csi;
	int i, ret;

	v4l2_subdev_init(sd, &mt6877_csi_ops);
	sd->internal_ops = &mt6877_csi_internal_ops;
	sd->flags = V4L2_SUBDEV_FL_HAS_DEVNODE;
	sd->owner = THIS_MODULE;
	sd->dev = cam->dev;
	strscpy(sd->name, "mt6877-csi", sizeof(sd->name));
	sd->entity.function = MEDIA_ENT_F_VID_IF_BRIDGE;
	sd->entity.ops = &mt6877_csi_entity_ops;
	for (i = 0; i < MT6877_CAM_PORTS; i++)
		cam->csi_pads[i].flags = MEDIA_PAD_FL_SINK;
	cam->csi_pads[CSI_PAD_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&sd->entity, CSI_NUM_PADS, cam->csi_pads);
	if (ret)
		return ret;

	ret = v4l2_subdev_init_finalize(sd);
	if (ret)
		return ret;

	ret = v4l2_device_register_subdev(&cam->v4l2_dev, sd);
	if (ret)
		v4l2_subdev_cleanup(sd);

	return ret;
}

static int mt6877_cam_init_video(struct mt6877_cam *cam)
{
	struct v4l2_format f = {
		.fmt.pix = {
			.width = MT6877_CAM_DEF_WIDTH,
			.height = MT6877_CAM_DEF_HEIGHT,
		},
	};
	struct video_device *vdev = &cam->vdev;
	struct vb2_queue *q = &cam->queue;
	int ret;

	mt6877_cam_try_fmt(NULL, NULL, &f);
	cam->pix = f.fmt.pix;

	q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	q->io_modes = VB2_MMAP | VB2_DMABUF;
	q->drv_priv = cam;
	q->buf_struct_size = sizeof(struct mt6877_cam_buf);
	q->ops = &mt6877_cam_vb2_ops;
	q->mem_ops = &vb2_dma_contig_memops;
	q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	q->min_queued_buffers = 1;
	q->allow_cache_hints = 1;
	q->lock = &cam->lock;
	q->dev = cam->dev;
	ret = vb2_queue_init(q);
	if (ret)
		return ret;

	cam->vdev_pad.flags = MEDIA_PAD_FL_SINK | MEDIA_PAD_FL_MUST_CONNECT;
	ret = media_entity_pads_init(&vdev->entity, 1, &cam->vdev_pad);
	if (ret)
		return ret;

	strscpy(vdev->name, "mt6877-camsv", sizeof(vdev->name));
	vdev->entity.ops = &mt6877_cam_vdev_entity_ops;
	vdev->v4l2_dev = &cam->v4l2_dev;
	vdev->fops = &mt6877_cam_fops;
	vdev->ioctl_ops = &mt6877_cam_ioctl_ops;
	vdev->release = video_device_release_empty;
	vdev->device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING |
			    V4L2_CAP_IO_MC;
	vdev->queue = q;
	vdev->lock = &cam->lock;
	video_set_drvdata(vdev, cam);
	ret = video_register_device(vdev, VFL_TYPE_VIDEO, -1);
	if (ret)
		return ret;

	ret = media_create_pad_link(&cam->csi.entity, CSI_PAD_SOURCE,
				    &vdev->entity, 0, MEDIA_LNK_FL_ENABLED |
				    MEDIA_LNK_FL_IMMUTABLE);
	if (ret)
		vb2_video_unregister_device(vdev);

	return ret;
}

static void mt6877_cam_unmap_header(void *data)
{
	struct iommu_domain *domain = iommu_get_domain_for_dev(data);

	iommu_unmap(domain, domain->geometry.aperture_start, PAGE_SIZE);
}

/*
 * The writer puts a header with a time stamp at the very start of its address
 * range, once per picture and whatever the settings are. Nobody reads it, but
 * without a page there each one is a fault of the IOMMU.
 */
static int mt6877_cam_map_header(struct mt6877_cam *cam)
{
	struct iommu_domain *domain = iommu_get_domain_for_dev(cam->dev);
	void *page;
	int ret;

	if (!domain)
		return 0;

	page = (void *)devm_get_free_pages(cam->dev, GFP_KERNEL | __GFP_ZERO, 0);
	if (!page)
		return -ENOMEM;

	ret = iommu_map(domain, domain->geometry.aperture_start,
			virt_to_phys(page), PAGE_SIZE, IOMMU_WRITE, GFP_KERNEL);
	if (ret)
		return ret;

	return devm_add_action_or_reset(cam->dev, mt6877_cam_unmap_header, cam->dev);
}

static int mt6877_cam_probe(struct platform_device *pdev)
{
	static const char * const pd_names[] = { "cam", "csi" };
	const struct dev_pm_domain_attach_data pd_data = {
		.pd_names = pd_names,
		.num_pd_names = ARRAY_SIZE(pd_names),
		.pd_flags = PD_FLAG_DEV_LINK_ON,
	};
	struct device *dev = &pdev->dev;
	struct mt6877_cam *cam;
	int irq, ret;

	cam = devm_kzalloc_obj(dev, *cam);
	if (!cam)
		return -ENOMEM;

	cam->dev = dev;
	platform_set_drvdata(pdev, cam);
	INIT_LIST_HEAD(&cam->bufs);
	spin_lock_init(&cam->buf_lock);
	ret = devm_mutex_init(dev, &cam->lock);
	if (ret)
		return ret;

	cam->seninf = devm_platform_ioremap_resource_byname(pdev, "seninf");
	if (IS_ERR(cam->seninf))
		return PTR_ERR(cam->seninf);
	cam->phy = devm_platform_ioremap_resource_byname(pdev, "phy");
	if (IS_ERR(cam->phy))
		return PTR_ERR(cam->phy);
	cam->camsv = devm_platform_ioremap_resource_byname(pdev, "camsv");
	if (IS_ERR(cam->camsv))
		return PTR_ERR(cam->camsv);

	cam->num_clks = devm_clk_bulk_get_all(dev, &cam->clks);
	if (cam->num_clks < 0)
		return dev_err_probe(dev, cam->num_clks, "no clocks\n");

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(34));
	if (ret)
		return dev_err_probe(dev, ret, "no memory access\n");
	vb2_dma_contig_set_max_seg_size(dev, UINT_MAX);
	ret = mt6877_cam_map_header(cam);
	if (ret)
		return dev_err_probe(dev, ret, "no page for the headers\n");

	ret = devm_pm_domain_attach_list(dev, &pd_data, &cam->pds);
	if (ret < 0)
		return dev_err_probe(dev, ret, "no power domains\n");

	irq = platform_get_irq(pdev, 0);
	if (irq < 0)
		return irq;

	ret = devm_pm_runtime_enable(dev);
	if (ret)
		return ret;

	ret = devm_request_irq(dev, irq, mt6877_camsv_irq, 0, dev_name(dev),
			       cam);
	if (ret)
		return ret;

	cam->mdev.dev = dev;
	strscpy(cam->mdev.model, "MT6877 camera", sizeof(cam->mdev.model));
	media_device_init(&cam->mdev);
	cam->v4l2_dev.mdev = &cam->mdev;
	ret = v4l2_device_register(dev, &cam->v4l2_dev);
	if (ret)
		goto err_media;

	ret = mt6877_cam_init_csi(cam);
	if (ret)
		goto err_v4l2;

	ret = mt6877_cam_init_video(cam);
	if (ret)
		goto err_csi;

	v4l2_async_nf_init(&cam->notifier, &cam->v4l2_dev);
	cam->notifier.ops = &mt6877_cam_notifier_ops;
	ret = mt6877_cam_parse_sensors(cam);
	if (ret)
		goto err_notifier;

	ret = media_device_register(&cam->mdev);
	if (ret)
		goto err_notifier;

	ret = v4l2_async_nf_register(&cam->notifier);
	if (ret)
		goto err_media_reg;

	return 0;

err_media_reg:
	media_device_unregister(&cam->mdev);
err_notifier:
	v4l2_async_nf_cleanup(&cam->notifier);
	vb2_video_unregister_device(&cam->vdev);
err_csi:
	v4l2_device_unregister_subdev(&cam->csi);
	v4l2_subdev_cleanup(&cam->csi);
err_v4l2:
	v4l2_device_unregister(&cam->v4l2_dev);
err_media:
	media_device_cleanup(&cam->mdev);
	return ret;
}

static void mt6877_cam_remove(struct platform_device *pdev)
{
	struct mt6877_cam *cam = platform_get_drvdata(pdev);

	v4l2_async_nf_unregister(&cam->notifier);
	v4l2_async_nf_cleanup(&cam->notifier);
	media_device_unregister(&cam->mdev);
	vb2_video_unregister_device(&cam->vdev);
	v4l2_device_unregister_subdev(&cam->csi);
	v4l2_subdev_cleanup(&cam->csi);
	v4l2_device_unregister(&cam->v4l2_dev);
	media_device_cleanup(&cam->mdev);
}

static int mt6877_cam_runtime_resume(struct device *dev)
{
	struct mt6877_cam *cam = dev_get_drvdata(dev);

	return clk_bulk_prepare_enable(cam->num_clks, cam->clks);
}

static int mt6877_cam_runtime_suspend(struct device *dev)
{
	struct mt6877_cam *cam = dev_get_drvdata(dev);

	clk_bulk_disable_unprepare(cam->num_clks, cam->clks);

	return 0;
}

static DEFINE_RUNTIME_DEV_PM_OPS(mt6877_cam_pm_ops, mt6877_cam_runtime_suspend,
				 mt6877_cam_runtime_resume, NULL);

static const struct of_device_id mt6877_cam_of_match[] = {
	{ .compatible = "mediatek,mt6877-camera" },
	{ }
};
MODULE_DEVICE_TABLE(of, mt6877_cam_of_match);

static struct platform_driver mt6877_cam_driver = {
	.probe = mt6877_cam_probe,
	.remove = mt6877_cam_remove,
	.driver = {
		.name = "mt6877-camera",
		.of_match_table = mt6877_cam_of_match,
		.pm = pm_ptr(&mt6877_cam_pm_ops),
	},
};
module_platform_driver(mt6877_cam_driver);

MODULE_DESCRIPTION("MediaTek MT6877 camera interface");
MODULE_AUTHOR("Aeron");
MODULE_LICENSE("GPL");
