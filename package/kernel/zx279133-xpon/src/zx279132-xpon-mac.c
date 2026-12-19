// SPDX-License-Identifier: GPL-2.0-only
/*
 * ZTE ZX279132 xPON SerDes, PON CRM, and XG-PON/XGS-PON MAC hardware driver
 */

#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/jiffies.h>
#include <linux/random.h>
#include <linux/unaligned.h>
#include <linux/zx279132_pon_np.h>

#include "zx279132-xpon-private.h"

/* Top-level PON wrapper registers (byte offsets from pon_base 0x17000000) */
#define PON_TOP_MODE_REG		0x0018
#define PON_TOP_INT_STATUS		0x0040
#define PON_TOP_INT_MASK		0x0044
#define PON_TOP_INT_LP			BIT(6)
#define PON_TOP_INT_XGMAC		BIT(7)

/* GMAC subwindow (pon_base + 0x40000 + idx * 4) */
#define ZX_GMAC_BASE_OFF		0x40000
#define ZX_GMAC_CFG_1000		0x1000
#define ZX_GMAC_LOS_STATUS		0x1005

/* XMAC register word indices (pon_base + idx * 4) */
#define XMAC_PON_MODE			0x00006
#define XMAC_MAX_PLI			0x00008
#define XMAC_LINK_EN			0x00009
#define XMAC_TOP_IRQ_CFG		0x00011
#define XMAC_GLB_CTRL_1A		0x0001a
#define XMAC_SOFT_RST			0x16000
#define XMAC_GLB_EN			0x16001
#define XMAC_INT_EN			0x16003
#define XMAC_INT_STA			0x16004
#define XMAC_INT_PRI0			0x16005
#define XMAC_INT_PRI1			0x16006

#define XMAC_INT_RG_REQ			BIT(1)
#define XMAC_INT_DPLM			BIT(2)
#define XMAC_INT_SN_REQ			BIT(3)
#define XMAC_INT_LODS			BIT(4)
#define XMAC_INT_PONID			BIT(5)
#define XMAC_INT_FWI			BIT(6)
#define XMAC_INT_BURST_EOP		BIT(7)
#define XMAC_INT_UTXC_ERR		BIT(8)

#define XMAC_DS_CFG			0x16100
#define XMAC_DS_SYNC_STA		0x16105
#define XMAC_DS_PLOAM_CNT		0x16109
#define XMAC_PON_ID_HI			0x1610b
#define XMAC_PON_ID_LO			0x1610c
#define XMAC_DS_WIN_11D			0x1611d
#define XMAC_PLOAM_RX_RDY		0x16147
#define XMAC_PLOAM_RX_DATA0		0x16148

#define XMAC_DGEM_CTRL			0x16200
#define XMAC_DGEM_CMD			0x16205
#define XMAC_DGEM_BUSY			0x16206
#define XMAC_DGEM_DATA			0x16207

#define XMAC_UKEY_DATA0			0x16314
#define XMAC_UKEY_CTRL			0x16318

#define XMAC_RX_GEM_CFG			0x16402
#define XMAC_OMCC_GEM_ID		0x16480

#define XMAC_ONU_STATE_ID		0x16500
#define XMAC_BWMAP_CFG			0x16501
#define XMAC_US_SPEED_PARA		0x16502
#define XMAC_RND_DELAY			0x16503
#define XMAC_EQD			0x16504
#define XMAC_PROFILE_EN			0x1650a
#define XMAC_RNG_TIME_ACK		0x1650b
#define XMAC_TCONT_BASE			0x1650f
#define XMAC_SUPERFRAME_CNT		0x16521
#define XMAC_SN_ALLOC0			0x1652d
#define XMAC_SN_ALLOC1			0x1652e
#define XMAC_US_TCONT_CFG_35		0x16535

#define XMAC_US_CFG			0x16600
#define XMAC_AUTO_MIC_EN		0x16611
#define XMAC_ACK_MIC0			0x16613
#define XMAC_ACK_MIC1			0x16614
#define XMAC_REG_ID0			0x16615
#define XMAC_REG_MIC0			0x1661e
#define XMAC_REG_MIC1			0x1661f
#define XMAC_PROF_CTRL(i)		(0x16620 + (i) * 5)
#define XMAC_PROF_PREAM0(i)		(0x16621 + (i) * 5)
#define XMAC_PROF_PREAM1(i)		(0x16622 + (i) * 5)
#define XMAC_PROF_DELIM0(i)		(0x16623 + (i) * 5)
#define XMAC_PROF_DELIM1(i)		(0x16624 + (i) * 5)
#define XMAC_TX_BURST_35		0x16635
#define XMAC_SN_HI			0x16636
#define XMAC_SN_LO			0x16637
#define XMAC_SN_TOL0			0x16639
#define XMAC_SN_TOL1			0x1663a
#define XMAC_SN_MSG_OPT			0x1663d
#define XMAC_SN_MIC0			0x1663e
#define XMAC_SN_MIC1			0x1663f
#define XMAC_PLOAM_TX_KICK		0x16642
#define XMAC_LASER_TIMING		0x16644
#define XMAC_PLOAM_TX_DATA0		0x166c2

#define XMAC_UGEM_CMD			0x16805
#define XMAC_UGEM_BUSY			0x16806
#define XMAC_UGEM_DATA			0x16807
#define XMAC_UGEM_KEY_CTRL		0x16810
#define XMAC_UGEM_KEY_D3		0x16828
#define XMAC_UGEM_KEY_D2		0x16829
#define XMAC_UGEM_KEY_D1		0x1682a
#define XMAC_UGEM_KEY_D0		0x1682b
#define XMAC_US_RATE_88E		0x1688e
#define XMAC_US_CTRL_89F		0x1689f

/* Counter registers (read-only / clear-on-read check) */
#define XMAC_LP_CTRL_0A			0x3000a
#define XMAC_LP_INT_STA			0x30027
#define XMAC_LP_INT_MASK		0x30028
#define XMAC_AUX_50040			0x50040
#define XMAC_AUX_500C0			0x500c0

/* mode_xgpon_nsyn_cfg (vid=55, XG-PON 10G/2.5G) for pon_serdes 0x16000000 */
static const u32 zx132_serdes_xgpon_nsyn[49] = {
	0x2af8c874, 0x41d124a0, 0x0105c787, 0x18d80200,
	0x21965008, 0x00190002, 0x00000800, 0x00020525,
	0x8f000300, 0x0043000a, 0x0c633930, 0x000000ab,
	0x00000020, 0x00002000, 0x00000000, 0x00ff0000,
	0x05a81140, 0x00000000, 0x0f00296a, 0xa00d2210,
	0x0000000d, 0x00000000, 0x00000080, 0x00000000,
	0x200514a8, 0x00000091, 0x01000000, 0x00003a00,
	0x005fff0f, 0x00000002, 0x000000da, 0x00000048,
	0x00000000, 0x00000400, 0xffff0000, 0x10000000,
	0x0000001c, 0x00000100, 0xa352943f, 0x33333333,
	0x33333333, 0x03003333, 0x00000818, 0x0000000d,
	0x00000000, 0x00000000, 0x00000080, 0x00010000,
	0x00000000,
};

/* ZX279133 mode_xgpon_nsyn_cfg (vid=104, XG-PON 10G/2.5G) */
static const u32 zx133_serdes_xgpon_nsyn[49] = {
	0xe0000004, 0x50a840a1, 0x013e860f, 0x0210c073,
	0x00000048, 0x00000000, 0x00ff8000, 0x00238520,
	0x80000200, 0x00030000, 0x0c633830, 0x00000007,
	0x00000020, 0x00002000, 0x00000000, 0x00ff0000,
	0x05a85100, 0x00000000, 0x0f002b2a, 0x60002200,
	0x34000003, 0x00000100, 0x00000080, 0x00000000,
	0x200554a8, 0x63f48091, 0x01000000, 0x10cb3f00,
	0xa9404000, 0x10670002, 0x000000da, 0xf20000c8,
	0x103f103f, 0x01000200, 0x00020001, 0x10000000,
	0x0000001c, 0x802dc100, 0x000000ff, 0x55555500,
	0x55555555, 0x00555555, 0x30000818, 0x40002000,
	0x0000000c, 0x01000000, 0x00000080, 0x00010000,
	0x00000000,
};

u32 zx_xmac_read(struct zx_xpon *xpon, u32 idx)
{
	if (!xpon->pon_base)
		return 0;
	return readl(xpon->pon_base + (idx << 2));
}

void zx_xmac_write(struct zx_xpon *xpon, u32 idx, u32 val)
{
	if (!xpon->pon_base)
		return;
	writel(val, xpon->pon_base + (idx << 2));
}

u32 zx_gmac_read(struct zx_xpon *xpon, u32 idx)
{
	if (!xpon->pon_base)
		return 0;
	return readl(xpon->pon_base + ZX_GMAC_BASE_OFF + (idx << 2));
}

void zx_gmac_write(struct zx_xpon *xpon, u32 idx, u32 val)
{
	if (!xpon->pon_base)
		return;
	writel(val, xpon->pon_base + ZX_GMAC_BASE_OFF + (idx << 2));
}

bool zx_xpon_hw_serdes_rx_ready(struct zx_xpon *xpon)
{
	if (!xpon->pon_serdes)
		return false;
	if (!xpon->is_zx279133 &&
	    (!xpon->pon_serdes_pll ||
	     !(readl(xpon->pon_serdes_pll + 0x20) & BIT(0))))
		return false;
	return (readl(xpon->pon_serdes + 0xd0) & BIT(0)) &&
	       (readl(xpon->pon_serdes + 0xe4) & BIT(1));
}

bool zx_xpon_hw_mac_los(struct zx_xpon *xpon)
{
	if (!xpon->hw_initialized)
		return true;
	if (xpon->active_mode == AIROHA_XPON_MODE_XGPON ||
	    xpon->active_mode == AIROHA_XPON_MODE_XGSPON)
		return (zx_xmac_read(xpon, XMAC_DS_SYNC_STA) & BIT(4)) != 0;
	return !(zx_gmac_read(xpon, ZX_GMAC_LOS_STATUS) & BIT(5));
}

bool zx_xpon_hw_xgtc_synced(struct zx_xpon *xpon)
{
	if (!xpon->hw_initialized)
		return false;
	return !(zx_xmac_read(xpon, XMAC_DS_SYNC_STA) & BIT(4));
}

static void zx_pon_pll_cfg(struct zx_xpon *xpon)
{
	u32 v;

	if (!xpon->top_crm)
		return;

	if (xpon->is_zx279133) {
		v = (readl(xpon->top_crm + 0x10) & ~0x30U) | 0x20U;
		writel(v, xpon->top_crm + 0x10);
		writel(readl(xpon->top_crm + 0xc4) | 0x10000000U,
		       xpon->top_crm + 0xc4);
		writel(0x00202054U, xpon->top_crm + 0xc0);
		writel(0x042673e2U, xpon->top_crm + 0xc4);
		v = readl(xpon->top_crm + 0x0c) | 0x200U;
		writel(v, xpon->top_crm + 0x0c);
		writel(v & ~0x100U, xpon->top_crm + 0x0c);
		return;
	}

	v = (readl(xpon->top_crm + 0x10) & ~0x30U) | 0x20U;
	writel(v, xpon->top_crm + 0x10);
	writel(0x20202054U, xpon->top_crm + 0xc0);
	writel(0x0a2673e3U, xpon->top_crm + 0xc4);
	writel(readl(xpon->top_crm + 0xc4) | 0x10000000U,
	       xpon->top_crm + 0xc4);
	v = (readl(xpon->top_crm + 0x0c) | 0x200U) & ~0x100U;
	writel(v, xpon->top_crm + 0x0c);
}

static void zx_an1_pll_gpon_cfg(struct zx_xpon *xpon)
{
	u32 v;
	int ret;

	if (!xpon->pon_serdes_pll)
		return;

	writel(0x2af8c074U, xpon->pon_serdes_pll + 0x00);
	writel(0x447424a0U, xpon->pon_serdes_pll + 0x04);
	writel(0x01050700U, xpon->pon_serdes_pll + 0x08);
	writel(0x00000107U, xpon->pon_serdes_pll + 0x0c);
	writel(0x00003100U, xpon->pon_serdes_pll + 0x10);
	writel(0x4000003aU, xpon->pon_serdes_pll + 0x14);
	writel(0x00000002U, xpon->pon_serdes_pll + 0x18);
	writel(0x00130000U, xpon->pon_serdes_pll + 0x1c);
	writel(readl(xpon->pon_serdes_pll + 0x10) | 0x1U,
	       xpon->pon_serdes_pll + 0x10);

	ret = readl_poll_timeout(xpon->pon_serdes_pll + 0x20, v, v & BIT(0),
				 10, 20000);
	if (ret)
		dev_warn(xpon->dev,
			 "PON AN1 PLL lock timeout (0x20=0x%08x)\n",
			 readl(xpon->pon_serdes_pll + 0x20));
}

static void zx_pon_serdes_mode_set(struct zx_xpon *xpon,
				   enum airoha_xpon_mode mode)
{
	unsigned int i;

	if (!xpon->pon_serdes)
		return;

	if (xpon->is_zx279133) {
		for (i = 0; i < ARRAY_SIZE(zx133_serdes_xgpon_nsyn); i++)
			writel(zx133_serdes_xgpon_nsyn[i],
			       xpon->pon_serdes + i * 4);

		if (mode == AIROHA_XPON_MODE_XGSPON) {
			writel(0x00238120U, xpon->pon_serdes + 0x1c);
			writel(0x80001000U, xpon->pon_serdes + 0x20);
			writel(0x00020000U, xpon->pon_serdes + 0x24);
			writel(0x00000e46U, xpon->pon_serdes + 0x2c);
			writel(0x802dc500U, xpon->pon_serdes + 0x94);
		}
		return;
	}

	for (i = 0; i < ARRAY_SIZE(zx132_serdes_xgpon_nsyn); i++)
		writel(zx132_serdes_xgpon_nsyn[i], xpon->pon_serdes + i * 4);

	if (mode == AIROHA_XPON_MODE_XGSPON) {
		writel(0x00020125U, xpon->pon_serdes + 0x1c);
		writel(0x0042000aU, xpon->pon_serdes + 0x24);
		writel(0x04681140U, xpon->pon_serdes + 0x40);
		writel(0x0f00281aU, xpon->pon_serdes + 0x48);
		writel(0x0000005cU, xpon->pon_serdes + 0x90);
		writel(0x00000500U, xpon->pon_serdes + 0x94);
	}
}

static int zx_pon_clk_reset_init(struct zx_xpon *xpon,
				 enum airoha_xpon_mode mode)
{
	u32 v;
	int ret;

	zx_pon_pll_cfg(xpon);

	if (xpon->top_crm) {
		writel(readl(xpon->top_crm + 0x44) | BIT(0),
		       xpon->top_crm + 0x44);
		writel(readl(xpon->top_crm + 0x48) | 0x1fd7U,
		       xpon->top_crm + 0x48);

		writel(readl(xpon->top_crm + 0x70) & ~(BIT(0) | BIT(1)),
		       xpon->top_crm + 0x70);
		if (!xpon->is_zx279133)
			writel(readl(xpon->top_crm + 0x60) & ~BIT(9),
			       xpon->top_crm + 0x60);
		msleep(10);
		writel(readl(xpon->top_crm + 0x70) | BIT(0),
		       xpon->top_crm + 0x70);
		if (!xpon->is_zx279133)
			writel(readl(xpon->top_crm + 0x60) | BIT(9),
			       xpon->top_crm + 0x60);
		writel(readl(xpon->top_crm + 0x70) | BIT(1),
		       xpon->top_crm + 0x70);
	}

	if (!xpon->is_zx279133)
		zx_an1_pll_gpon_cfg(xpon);
	zx_pon_serdes_mode_set(xpon, mode);

	if (xpon->pon_serdes) {
		v = (readl(xpon->pon_serdes + 0x90) & ~0x6000U) | 0x4000U;
		writel(v, xpon->pon_serdes + 0x90);
		writel(readl(xpon->pon_serdes + 0x40) | 0x8000U,
		       xpon->pon_serdes + 0x40);
		if (!xpon->is_zx279133) {
			v = ((readl(xpon->pon_serdes + 0x7c) | 0x40000000U) &
			     0xc0ffffffU) | 0x15000000U;
			writel(v, xpon->pon_serdes + 0x7c);

			v = readl(xpon->pon_serdes + 0x80);
			v = ((((v | 0x1000U) & 0xfffff000U) | 0x0ff0U | 0x10000000U) &
			     0xf000ffffU) | 0x0ff00000U;
			writel(v, xpon->pon_serdes + 0x80);

			writel(0x00808020U, xpon->pon_serdes + 0xb4);
			writel(0x20200000U, xpon->pon_serdes + 0xb0);
		}
		writel(readl(xpon->pon_serdes + 0x54) | 0x1U,
		       xpon->pon_serdes + 0x54);

		ret = readl_poll_timeout(xpon->pon_serdes + 0xd0, v, v & BIT(0),
					 10, 20000);
		if (ret)
			dev_warn(xpon->dev,
				 "PON SerDes lock timeout (0xd0=0x%08x 0xe4=0x%08x)\n",
				 readl(xpon->pon_serdes + 0xd0),
				 readl(xpon->pon_serdes + 0xe4));
	}

	return 0;
}

static void zx_xmac_pon_mode_set(struct zx_xpon *xpon,
				 enum airoha_xpon_mode mode)
{
	u32 v;

	v = zx_xmac_read(xpon, XMAC_PON_MODE) & ~0x0fU;
	if (mode == AIROHA_XPON_MODE_XGSPON) {
		zx_xmac_write(xpon, XMAC_PON_MODE, v | 0x7U);
		zx_xmac_write(xpon, XMAC_US_RATE_88E, 0x5U);
	} else {
		zx_xmac_write(xpon, XMAC_PON_MODE, v | 0x3U);
		zx_xmac_write(xpon, XMAC_US_RATE_88E, 0x20U);
	}

	v = zx_xmac_read(xpon, XMAC_DS_WIN_11D) | 0x000ffc00U;
	zx_xmac_write(xpon, XMAC_DS_WIN_11D, v);
}

void zx_xpon_hw_set_upstream_enable(struct zx_xpon *xpon, bool enable)
{
	unsigned long flags;
	u32 v;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	v = zx_xmac_read(xpon, XMAC_US_CFG);
	if (enable)
		v = (v | BIT(1)) & ~(BIT(0) | BIT(3));
	else
		v = (v | BIT(0)) & ~(BIT(1) | BIT(3));
	zx_xmac_write(xpon, XMAC_US_CFG, v);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_set_downstream_enable(struct zx_xpon *xpon, bool enable)
{
	unsigned long flags;
	u32 v;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	v = zx_xmac_read(xpon, XMAC_DS_CFG);
	if (enable)
		v |= BIT(0);
	else
		v &= ~BIT(0);
	zx_xmac_write(xpon, XMAC_DS_CFG, v);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_set_sn(struct zx_xpon *xpon, const u8 sn[8])
{
	zx_xmac_write(xpon, XMAC_SN_HI, get_unaligned_be32(sn));
	zx_xmac_write(xpon, XMAC_SN_LO, get_unaligned_be32(sn + 4));
}

void zx_xpon_hw_set_reg_id(struct zx_xpon *xpon, const u8 reg_id[36])
{
	int i;

	for (i = 0; i < 9; i++)
		zx_xmac_write(xpon, XMAC_REG_ID0 + i,
			      get_unaligned_be32(reg_id + i * 4));
}

void zx_xpon_hw_set_onu_state(struct zx_xpon *xpon,
			      enum zx_xgpon_onu_state state, u16 onu_id)
{
	unsigned long flags;
	u32 v;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	v = zx_xmac_read(xpon, XMAC_ONU_STATE_ID);
	v = (v & ~0x03ff001fU) |
	    (((u32)(onu_id & 0x3ffU)) << 16) |
	    ((u32)state & 0x1fU);
	zx_xmac_write(xpon, XMAC_ONU_STATE_ID, v);

	v = zx_xmac_read(xpon, XMAC_LINK_EN);
	if (state == ZX_XGPON_O5)
		v |= BIT(16);
	else
		v &= ~(BIT(16) | BIT(0));
	zx_xmac_write(xpon, XMAC_LINK_EN, v);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_set_sn_alloc_enable(struct zx_xpon *xpon, bool enable)
{
	unsigned long flags;
	u32 v, alloc_bits;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	if (xpon->active_mode == AIROHA_XPON_MODE_XGSPON) {
		alloc_bits = 0x3feU | (enable ? BIT(14) : 0);
		v = (zx_xmac_read(xpon, XMAC_SN_ALLOC0) & 0x0000ffffU) |
		    (alloc_bits << 16);
		zx_xmac_write(xpon, XMAC_SN_ALLOC0, v);
		v = (zx_xmac_read(xpon, XMAC_SN_ALLOC1) & 0x0000ffffU) |
		    (alloc_bits << 16);
		zx_xmac_write(xpon, XMAC_SN_ALLOC1, v);
	} else {
		alloc_bits = 0x3ffU | (enable ? BIT(14) : 0);
		v = (zx_xmac_read(xpon, XMAC_SN_ALLOC0) & 0x0000ffffU) |
		    (alloc_bits << 16);
		zx_xmac_write(xpon, XMAC_SN_ALLOC0, v);
	}
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_set_default_profiles(struct zx_xpon *xpon)
{
	unsigned long flags;
	u32 v;
	int i;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	memset(xpon->burst_profiles, 0, sizeof(xpon->burst_profiles));
	v = zx_xmac_read(xpon, XMAC_PROFILE_EN) & ~0x00000fffU;
	zx_xmac_write(xpon, XMAC_PROFILE_EN, v);

	for (i = 0; i < 4; i++) {
		zx_xmac_write(xpon, XMAC_PROF_CTRL(i), 0x00190808U);
		zx_xmac_write(xpon, XMAC_PROF_PREAM0(i), 0xaaaaaaaaU);
		zx_xmac_write(xpon, XMAC_PROF_PREAM1(i), 0xaaaaaaaaU);
		zx_xmac_write(xpon, XMAC_PROF_DELIM0(i), 0x85b3095fU);
		zx_xmac_write(xpon, XMAC_PROF_DELIM1(i), 0xab5983b2U);
	}
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

int zx_xpon_hw_set_profile(struct zx_xpon *xpon, const u8 msg[48])
{
	u8 idx = msg[4] & 0x3;
	bool is_10g_us = !!(msg[4] & BIT(2));
	u8 ver = (msg[4] >> 4) & 0xf;
	u8 fec = msg[5] & 0x1;
	u8 delim_len = msg[6] & 0xf;
	u8 pream_len = msg[15] & 0xf;
	u8 pream_rep = xpon->active_mode == AIROHA_XPON_MODE_XGSPON ?
			       msg[16] : (msg[16] & 0x1f);
	u8 pream[8] = {};
	u8 delim[8] = {};
	unsigned long flags;
	u32 v, ctrl, pream0, pream1, delim0, delim1;

	if (xpon->active_mode == AIROHA_XPON_MODE_XGPON && is_10g_us)
		return -EOPNOTSUPP;
	if (xpon->active_mode == AIROHA_XPON_MODE_XGSPON && !is_10g_us)
		return -EOPNOTSUPP;

	if (pream_len == 0 || pream_len > 8 || delim_len > 8)
		return -EINVAL;

	memcpy(pream, msg + 17, pream_len);
	memcpy(delim, msg + 7, delim_len);

	ctrl = ((u32)pream_rep << 16) | ((u32)delim_len << 8) | pream_len;
	pream0 = get_unaligned_be32(pream);
	pream1 = get_unaligned_be32(pream + 4);
	delim0 = get_unaligned_be32(delim);
	delim1 = get_unaligned_be32(delim + 4);

	spin_lock_irqsave(&xpon->hw_lock, flags);
	v = zx_xmac_read(xpon, XMAC_PROFILE_EN);
	if (xpon->burst_profiles[idx].valid &&
	    xpon->burst_profiles[idx].fec == fec &&
	    xpon->burst_profiles[idx].ctrl == ctrl &&
	    xpon->burst_profiles[idx].pream0 == pream0 &&
	    xpon->burst_profiles[idx].pream1 == pream1 &&
	    xpon->burst_profiles[idx].delim0 == delim0 &&
	    xpon->burst_profiles[idx].delim1 == delim1 &&
	    (v & BIT(idx * 2))) {
		if (((v >> 8) & 0xfU) != ver) {
			v = (v & ~0x00000f00U) | ((u32)ver << 8);
			zx_xmac_write(xpon, XMAC_PROFILE_EN, v);
		}
		spin_unlock_irqrestore(&xpon->hw_lock, flags);
		return 0;
	}

	zx_xmac_write(xpon, XMAC_PROF_CTRL(idx), ctrl);
	zx_xmac_write(xpon, XMAC_PROF_PREAM0(idx), pream0);
	zx_xmac_write(xpon, XMAC_PROF_PREAM1(idx), pream1);
	zx_xmac_write(xpon, XMAC_PROF_DELIM0(idx), delim0);
	zx_xmac_write(xpon, XMAC_PROF_DELIM1(idx), delim1);

	v = (v & ~0x00000f00U) | ((u32)ver << 8);
	v |= BIT(idx * 2);
	if (fec)
		v |= BIT(idx * 2 + 1);
	else
		v &= ~BIT(idx * 2 + 1);
	zx_xmac_write(xpon, XMAC_PROFILE_EN, v);

	xpon->burst_profiles[idx].valid = true;
	xpon->burst_profiles[idx].fec = fec;
	xpon->burst_profiles[idx].ctrl = ctrl;
	xpon->burst_profiles[idx].pream0 = pream0;
	xpon->burst_profiles[idx].pream1 = pream1;
	xpon->burst_profiles[idx].delim0 = delim0;
	xpon->burst_profiles[idx].delim1 = delim1;
	spin_unlock_irqrestore(&xpon->hw_lock, flags);

	return 0;
}

void zx_xpon_hw_set_upstream_speed_para(struct zx_xpon *xpon)
{
	unsigned long flags;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	if (xpon->active_mode == AIROHA_XPON_MODE_XGSPON)
		zx_xmac_write(xpon, XMAC_US_SPEED_PARA, 0xaa18U);
	else
		zx_xmac_write(xpon, XMAC_US_SPEED_PARA, 0x2a86U);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

static void zx_xmac_set_max_pli(struct zx_xpon *xpon, u32 max_tconts)
{
	u32 pli = (max_tconts == 32) ? 0x12cU : 0x320U;
	u32 v = (zx_xmac_read(xpon, XMAC_MAX_PLI) & ~0x1fffU) | pli;

	zx_xmac_write(xpon, XMAC_MAX_PLI, v);
}

u32 zx_xpon_hw_set_random_delay(struct zx_xpon *xpon)
{
	u32 sn_lo = zx_xmac_read(xpon, XMAC_SN_LO);
	u32 sf = zx_xmac_read(xpon, XMAC_SUPERFRAME_CNT);
	u32 rnd;

	get_random_bytes(&rnd, sizeof(rnd));
	rnd = (rnd ^ (sn_lo << 8) ^ sf ^ (u32)jiffies) % 0x1d28fU;
	rnd &= 0x1ffffU;
	zx_xmac_write(xpon, XMAC_RND_DELAY, rnd);
	xpon->random_delay = rnd;
	return rnd;
}

void zx_xpon_hw_set_eqd(struct zx_xpon *xpon, u32 eqd_val, u8 eqd_flag)
{
	unsigned long flags;
	u32 frame_bytes = xpon->active_mode == AIROHA_XPON_MODE_XGSPON ?
				  155520U : 38880U;
	u32 old, cur_bits, target_bits, subbits, byte_off, frames, intra;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	old = zx_xmac_read(xpon, XMAC_EQD);
	intra = old & 0x3ffffU;
	frames = (old >> 18) & 0x1fU;
	subbits = (old >> 23) & 0x7U;
	cur_bits = ((frames * frame_bytes + intra) << 3) + subbits;
	if (xpon->active_mode == AIROHA_XPON_MODE_XGSPON)
		cur_bits >>= 2;

	if (eqd_flag & 0x1)
		target_bits = eqd_val;
	else if (eqd_flag & 0x2)
		target_bits = cur_bits > eqd_val ? cur_bits - eqd_val : 0;
	else
		target_bits = cur_bits + eqd_val;

	xpon->eqd = target_bits;
	if (xpon->active_mode == AIROHA_XPON_MODE_XGSPON)
		target_bits <<= 2;

	subbits = target_bits & 0x7U;
	byte_off = target_bits >> 3;
	frames = (byte_off / frame_bytes) & 0x1fU;
	intra = (byte_off % frame_bytes) & 0x3ffffU;

	zx_xmac_write(xpon, XMAC_EQD,
		      (old & 0xfc000000U) | (subbits << 23) |
		      (frames << 18) | intra);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_write_sn_mic(struct zx_xpon *xpon, const u8 mic[8])
{
	unsigned long flags;
	u32 v, opt;

	opt = xpon->active_mode == AIROHA_XPON_MODE_XGSPON ? 3U : 0U;
	spin_lock_irqsave(&xpon->hw_lock, flags);
	v = (zx_xmac_read(xpon, XMAC_SN_MSG_OPT) & 0x00ffffffU) | (opt << 24);
	zx_xmac_write(xpon, XMAC_SN_MSG_OPT, v);
	zx_xmac_write(xpon, XMAC_SN_MIC0, get_unaligned_be32(mic));
	zx_xmac_write(xpon, XMAC_SN_MIC1, get_unaligned_be32(mic + 4));
	v = zx_xmac_read(xpon, XMAC_AUTO_MIC_EN) | BIT(0);
	zx_xmac_write(xpon, XMAC_AUTO_MIC_EN, v);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_write_reg_mic(struct zx_xpon *xpon, const u8 mic[8])
{
	unsigned long flags;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	zx_xmac_write(xpon, XMAC_REG_MIC0, get_unaligned_be32(mic));
	zx_xmac_write(xpon, XMAC_REG_MIC1, get_unaligned_be32(mic + 4));
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_write_ack_mic(struct zx_xpon *xpon, const u8 mic[8])
{
	unsigned long flags;
	u32 v;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	zx_xmac_write(xpon, XMAC_ACK_MIC0, get_unaligned_be32(mic));
	zx_xmac_write(xpon, XMAC_ACK_MIC1, get_unaligned_be32(mic + 4));
	v = zx_xmac_read(xpon, XMAC_AUTO_MIC_EN) | BIT(1);
	zx_xmac_write(xpon, XMAC_AUTO_MIC_EN, v);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_write_unicast_key(struct zx_xpon *xpon, const u8 key[16],
				  u8 key_idx)
{
	unsigned long flags;
	u32 v;
	int i;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	for (i = 0; i < 100; i++) {
		v = zx_xmac_read(xpon, XMAC_UKEY_CTRL);
		if (!(v & BIT(29)))
			break;
		udelay(1);
	}
	for (i = 0; i < 4; i++)
		zx_xmac_write(xpon, XMAC_UKEY_DATA0 + i,
			      get_unaligned_be32(key + i * 4));
	v = (v & 0x1fffffffU) | (((u32)(key_idx & 0x3U)) << 30) | BIT(29);
	zx_xmac_write(xpon, XMAC_UKEY_CTRL, v);
	for (i = 0; i < 100; i++) {
		if (!(zx_xmac_read(xpon, XMAC_UKEY_CTRL) & BIT(0)))
			break;
		udelay(1);
	}
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_write_ugemt_key(struct zx_xpon *xpon, const u8 key[16],
				u8 key_idx)
{
	unsigned long flags;
	u32 v;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	v = zx_xmac_read(xpon, XMAC_UGEM_KEY_CTRL) & ~BIT(2);
	zx_xmac_write(xpon, XMAC_UGEM_KEY_CTRL, v);

	zx_xmac_write(xpon, XMAC_UGEM_KEY_D0, get_unaligned_be32(key));
	zx_xmac_write(xpon, XMAC_UGEM_KEY_D1, get_unaligned_be32(key + 4));
	zx_xmac_write(xpon, XMAC_UGEM_KEY_D2, get_unaligned_be32(key + 8));
	zx_xmac_write(xpon, XMAC_UGEM_KEY_D3, get_unaligned_be32(key + 12));

	v = (v & ~0x3U) | (key_idx & 0x3U) | BIT(2);
	zx_xmac_write(xpon, XMAC_UGEM_KEY_CTRL, v);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_clear_ugemt_key(struct zx_xpon *xpon)
{
	unsigned long flags;
	u32 v;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	v = zx_xmac_read(xpon, XMAC_UGEM_KEY_CTRL) & ~BIT(2);
	zx_xmac_write(xpon, XMAC_UGEM_KEY_CTRL, v);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

static void zx_xmac_write_tcont_slot_locked(struct zx_xpon *xpon, u8 slot,
					    u16 alloc_id, bool enable)
{
	u32 hw_idx, reg, val, entry;

	if (slot >= ZX_XPON_MAX_TCONTS)
		return;

	/* Hardware slot 0 -> 0x1650f[15:0]; 0x1650f[31:16] is reserved;
	 * data slots 1..31 -> hw_idx 2..32 (0x16510[15:0] .. 0x1651f[15:0]).
	 */
	hw_idx = slot ? ((u32)slot + 1U) : 0U;
	reg = XMAC_TCONT_BASE + (hw_idx >> 1);
	val = zx_xmac_read(xpon, reg);
	entry = (alloc_id & 0x3fffU) | (enable ? BIT(14) : 0);

	if (hw_idx & 1U)
		val = (val & 0x0000ffffU) | (entry << 16);
	else
		val = (val & 0xffff0000U) | entry;
	zx_xmac_write(xpon, reg, val);
}

int zx_xpon_hw_gem_enable_ds(struct zx_xpon *xpon, u16 gem_id, bool multicast)
{
	unsigned long flags;
	u32 data = 0;
	int i;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	if (multicast)
		zx_xmac_write(xpon, XMAC_DGEM_CTRL,
			      zx_xmac_read(xpon, XMAC_DGEM_CTRL) | BIT(0));
	zx_xmac_write(xpon, XMAC_DGEM_CMD, (gem_id & 0xffffU) | BIT(27));
	for (i = 0; i < 4096; i++) {
		if (zx_xmac_read(xpon, XMAC_DGEM_BUSY))
			break;
	}
	data = zx_xmac_read(xpon, XMAC_DGEM_DATA);
	data |= multicast ? BIT(0) : BIT(1);

	zx_xmac_write(xpon, XMAC_DGEM_CMD, gem_id & 0xffffU);
	zx_xmac_write(xpon, XMAC_DGEM_DATA, data);
	for (i = 0; i < 4096; i++) {
		if (zx_xmac_read(xpon, XMAC_DGEM_BUSY))
			break;
	}
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
	return 0;
}

int zx_xpon_hw_gem_disable_ds(struct zx_xpon *xpon, u16 gem_id)
{
	unsigned long flags;
	u32 data = 0;
	int i;

	if (xpon->onu_id_valid && gem_id == xpon->omcc_gem_id)
		return 0;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	zx_xmac_write(xpon, XMAC_DGEM_CMD, (gem_id & 0xffffU) | BIT(27));
	for (i = 0; i < 4096; i++) {
		if (zx_xmac_read(xpon, XMAC_DGEM_BUSY))
			break;
	}
	data = zx_xmac_read(xpon, XMAC_DGEM_DATA);
	data &= ~(BIT(0) | BIT(1));

	zx_xmac_write(xpon, XMAC_DGEM_CMD, gem_id & 0xffffU);
	zx_xmac_write(xpon, XMAC_DGEM_DATA, data);
	for (i = 0; i < 4096; i++) {
		if (zx_xmac_read(xpon, XMAC_DGEM_BUSY))
			break;
	}
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
	return 0;
}

void zx_xpon_hw_gem_set_us_aes(struct zx_xpon *xpon, u16 gem_id, bool enable)
{
	unsigned long flags;
	int i;

	if (gem_id >= 0xffffU)
		return;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	zx_xmac_write(xpon, XMAC_UGEM_CMD, gem_id & 0xffffU);
	zx_xmac_write(xpon, XMAC_UGEM_DATA, enable ? 1U : 0U);
	for (i = 0; i < 4096; i++) {
		if (zx_xmac_read(xpon, XMAC_UGEM_BUSY))
			break;
	}
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

int zx_xpon_hw_tcont_find(struct zx_xpon *xpon, u16 alloc_id)
{
	unsigned long flags;
	int i;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	for (i = 1; i < ZX_XPON_MAX_TCONTS; i++) {
		if (xpon->tconts[i].active &&
		    xpon->tconts[i].alloc_id == alloc_id) {
			spin_unlock_irqrestore(&xpon->hw_lock, flags);
			return i;
		}
	}
	if (xpon->tconts[0].active && xpon->tconts[0].alloc_id == alloc_id) {
		spin_unlock_irqrestore(&xpon->hw_lock, flags);
		return 0;
	}
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
	return -ENOENT;
}

int zx_xpon_hw_create_omcc(struct zx_xpon *xpon, u16 onu_id)
{
	unsigned long flags;
	u32 v;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	zx_xmac_write_tcont_slot_locked(xpon, 0, onu_id, true);
	xpon->tconts[0].active = true;
	xpon->tconts[0].alloc_id = onu_id;
	xpon->omcc_gem_id = onu_id;

	v = (zx_xmac_read(xpon, XMAC_OMCC_GEM_ID) & 0xffff0000U) |
	    (onu_id & 0xffffU);
	zx_xmac_write(xpon, XMAC_OMCC_GEM_ID, v);
	if (onu_id <= 0x3feU)
		zx_xmac_write(xpon, 0x16410, onu_id);
	zx_xmac_write(xpon, 0x16897, onu_id);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);

	zx_xpon_hw_gem_set_us_aes(xpon, onu_id, false);
	zx_xpon_hw_gem_enable_ds(xpon, onu_id, false);
	return 0;
}

int zx_xpon_hw_tcont_alloc(struct zx_xpon *xpon, u16 alloc_id)
{
	unsigned long flags;
	int i, free_slot = -ENOSPC;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	for (i = 1; i < ZX_XPON_MAX_TCONTS; i++) {
		if (xpon->tconts[i].active &&
		    xpon->tconts[i].alloc_id == alloc_id) {
			spin_unlock_irqrestore(&xpon->hw_lock, flags);
			return i;
		}
		if (!xpon->tconts[i].active && free_slot < 0)
			free_slot = i;
	}
	if (free_slot > 0) {
		zx_xmac_write_tcont_slot_locked(xpon, free_slot, alloc_id, true);
		xpon->tconts[free_slot].active = true;
		xpon->tconts[free_slot].alloc_id = alloc_id;
	}
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
	return free_slot;
}

void zx_xpon_hw_tcont_remove(struct zx_xpon *xpon, u16 alloc_id)
{
	unsigned long flags;
	int i;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	for (i = 1; i < ZX_XPON_MAX_TCONTS; i++) {
		if (xpon->tconts[i].active &&
		    xpon->tconts[i].alloc_id == alloc_id) {
			zx_xmac_write_tcont_slot_locked(xpon, i, 0, false);
			xpon->tconts[i].active = false;
			xpon->tconts[i].alloc_id = 0;
		}
	}
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

void zx_xpon_hw_tcont_clear_all(struct zx_xpon *xpon)
{
	unsigned long flags;
	int i;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	for (i = 0; i < ZX_XPON_MAX_TCONTS; i++) {
		zx_xmac_write_tcont_slot_locked(xpon, i, 0, false);
		xpon->tconts[i].active = false;
		xpon->tconts[i].alloc_id = 0;
	}
	zx_xmac_write(xpon, XMAC_OMCC_GEM_ID,
		      zx_xmac_read(xpon, XMAC_OMCC_GEM_ID) & 0xffff0000U);
	zx_xmac_write(xpon, 0x16410, 0x3ffU);
	zx_xmac_write(xpon, 0x16897, 0x3ffU);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);
}

int zx_xpon_hw_send_ploam(struct zx_xpon *xpon, const u8 msg[48])
{
	unsigned long flags;
	int i;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	for (i = 0; i < 32; i++) {
		if (!(zx_xmac_read(xpon, XMAC_PLOAM_TX_KICK) & BIT(0)))
			break;
		udelay(2);
	}
	for (i = 0; i < 12; i++)
		zx_xmac_write(xpon, XMAC_PLOAM_TX_DATA0 + i,
			      get_unaligned_be32(msg + i * 4));
	zx_xmac_write(xpon, XMAC_PLOAM_TX_KICK, 1U);
	for (i = 0; i < 32; i++) {
		if (!(zx_xmac_read(xpon, XMAC_PLOAM_TX_KICK) & BIT(0)))
			break;
		udelay(2);
	}
	spin_unlock_irqrestore(&xpon->hw_lock, flags);

	xpon->stats.ploamu_tx++;
	memcpy(xpon->stats.last_ploamu, msg, 48);
	return 0;
}

int zx_xpon_hw_read_ploam(struct zx_xpon *xpon, u8 msg[48])
{
	unsigned long flags;
	int i;

	spin_lock_irqsave(&xpon->hw_lock, flags);
	if (!(zx_xmac_read(xpon, XMAC_PLOAM_RX_RDY) & BIT(0))) {
		spin_unlock_irqrestore(&xpon->hw_lock, flags);
		return -EAGAIN;
	}
	for (i = 0; i < 12; i++) {
		u32 w = zx_xmac_read(xpon, XMAC_PLOAM_RX_DATA0 + i);

		put_unaligned_be32(w, msg + i * 4);
	}
	zx_xmac_write(xpon, XMAC_PLOAM_RX_RDY, 0);
	spin_unlock_irqrestore(&xpon->hw_lock, flags);

	xpon->stats.ploamd_rx++;
	memcpy(xpon->stats.last_ploamd, msg, 48);
	return 0;
}

static void zx_xmac_hw_init_registers(struct zx_xpon *xpon,
				      enum airoha_xpon_mode mode)
{
	u32 v;

	/* Soft reset XMAC */
	v = zx_xmac_read(xpon, XMAC_SOFT_RST);
	zx_xmac_write(xpon, XMAC_SOFT_RST, v | 0x1fU);
	udelay(2000);

	zx_xmac_pon_mode_set(xpon, mode);
	zx_xmac_set_max_pli(xpon, ZX_XPON_MAX_TCONTS);

	v = zx_xmac_read(xpon, XMAC_PON_ID_HI) | BIT(19);
	zx_xmac_write(xpon, XMAC_PON_ID_HI, v);

	zx_xpon_hw_set_upstream_enable(xpon, false);
	zx_xpon_hw_set_downstream_enable(xpon, false);

	zx_xmac_write(xpon, XMAC_DS_CFG,
		      zx_xmac_read(xpon, XMAC_DS_CFG) | BIT(5));
	zx_xmac_write(xpon, XMAC_US_CFG,
		      zx_xmac_read(xpon, XMAC_US_CFG) | BIT(4) |
		      (xpon->is_zx279133 ? BIT(5) : 0U));
	zx_xmac_write(xpon, XMAC_US_CTRL_89F,
		      zx_xmac_read(xpon, XMAC_US_CTRL_89F) | BIT(0));

	v = zx_xmac_read(xpon, XMAC_GLB_CTRL_1A) & ~(BIT(2) | BIT(3));
	zx_xmac_write(xpon, XMAC_GLB_CTRL_1A, v);

	v = zx_xmac_read(xpon, XMAC_LINK_EN) & ~(BIT(16) | BIT(0));
	zx_xmac_write(xpon, XMAC_LINK_EN, v);

	zx_xmac_write(xpon, XMAC_GLB_EN,
		      zx_xmac_read(xpon, XMAC_GLB_EN) | BIT(0));
	zx_xmac_write(xpon, XMAC_AUX_50040, 0U);
	zx_xmac_write(xpon, XMAC_AUX_500C0, 0U);

	v = zx_xmac_read(xpon, XMAC_BWMAP_CFG);
	v = (v | BIT(16)) & ~BIT(17);
	if (mode == AIROHA_XPON_MODE_XGSPON)
		v |= BIT(2);
	zx_xmac_write(xpon, XMAC_BWMAP_CFG, v);

	v = (zx_xmac_read(xpon, XMAC_RX_GEM_CFG) & ~0x3fffU) | 0x8U;
	zx_xmac_write(xpon, XMAC_RX_GEM_CFG, v);

	zx_xmac_write(xpon, XMAC_LP_CTRL_0A,
		      zx_xmac_read(xpon, XMAC_LP_CTRL_0A) | BIT(0));
	zx_xmac_write(xpon, XMAC_TX_BURST_35,
		      zx_xmac_read(xpon, XMAC_TX_BURST_35) | BIT(0));

	zx_gmac_write(xpon, ZX_GMAC_CFG_1000,
		      zx_gmac_read(xpon, ZX_GMAC_CFG_1000) | BIT(16));

	v = zx_xmac_read(xpon, XMAC_LASER_TIMING) & ~0xffffU;
	v |= (mode == AIROHA_XPON_MODE_XGSPON) ? 0x1301U : 0x1b01U;
	zx_xmac_write(xpon, XMAC_LASER_TIMING, v);

	v = (zx_xmac_read(xpon, XMAC_US_TCONT_CFG_35) & ~0x1fU) |
	    ((mode == AIROHA_XPON_MODE_XGSPON) ? 0x11U : 0x05U);
	zx_xmac_write(xpon, XMAC_US_TCONT_CFG_35, v);
}

static void zx_xmac_irq_init(struct zx_xpon *xpon)
{
	u32 v;

	if (!xpon->pon_base)
		return;

	xpon->irq_masked_fallback = false;

	/* Clear stale statuses */
	zx_xmac_write(xpon, XMAC_INT_STA, 0xffffffffU);

	/* Route & enable XMAC interrupts matching fi_Configure_Interrupt_Init */
	zx_xmac_write(xpon, XMAC_INT_PRI0, 0x36db6cbeU);
	v = (zx_xmac_read(xpon, XMAC_INT_PRI1) & ~0x3fU) | 0x12U;
	zx_xmac_write(xpon, XMAC_INT_PRI1, v);

	v = (zx_xmac_read(xpon, XMAC_INT_EN) & ~0xffffU) | 0x00beU;
	zx_xmac_write(xpon, XMAC_INT_EN, v);

	v = (zx_xmac_read(xpon, XMAC_TOP_IRQ_CFG) & ~0xf0U) | 0x01U;
	zx_xmac_write(xpon, XMAC_TOP_IRQ_CFG, v);

	/* Unmask only XGMAC (bit 7) at PON top wrapper */
	writel(~(u32)PON_TOP_INT_XGMAC, xpon->pon_base + PON_TOP_INT_MASK);
}

int zx_xpon_hw_start_locked(struct zx_xpon *xpon)
{
	enum airoha_xpon_mode mode = xpon->active_mode;
	int ret;

	if (!xpon->pon_base || !xpon->pon_serdes ||
	    (!xpon->is_zx279133 && !xpon->pon_serdes_pll) || !xpon->top_crm)
		return -ENODEV;

	if (zx_xpon_mode_is_epon(mode))
		return -EOPNOTSUPP;

	/* Prepare shared NPPT / switch PON bridge path */
	ret = zx279132_eth_pon_hw_prepare();
	if (ret)
		dev_warn(xpon->dev, "eth PON prepare returned %d\n", ret);
	if (xpon->is_zx279133)
		writel(1U, xpon->pon_base + 0x0080);

	/* Select PON wrapper mode = 3 (XG-PON/XGS-PON) and init clocks/SerDes */
	writel(0x3U, xpon->pon_base + PON_TOP_MODE_REG);
	zx_pon_clk_reset_init(xpon, mode);

	zx_xmac_hw_init_registers(xpon, mode);

	/* Route GPIO31 pinmux to PON MAC hardware Burst-Enable (BEN) */
	if (xpon->pin_mux) {
		u32 pm = (readl(xpon->pin_mux + 0x08) & ~0x90U) | 0x80U;

		writel(pm, xpon->pin_mux + 0x08);
	}

	zx_xpon_hw_set_default_profiles(xpon);
	zx_xpon_hw_tcont_clear_all(xpon);
	zx_xpon_hw_clear_ugemt_key(xpon);

	if (xpon->identity.active_identity.serial_configured)
		zx_xpon_hw_set_sn(xpon,
				  xpon->identity.active_identity.serial_number);
	zx_xpon_hw_set_reg_id(xpon,
			      xpon->identity.active_identity.registration_id);

	zx_xpon_hw_set_onu_state(xpon, ZX_XGPON_O1, 0x3ff);
	zx_xpon_hw_set_sn_alloc_enable(xpon, false);
	zx_xpon_hw_set_downstream_enable(xpon, true);

	zx_xmac_irq_init(xpon);
	xpon->hw_initialized = true;
	xpon->stats.rx_start_count++;
	xpon->stats.full_reinit_count++;

	return 0;
}

void zx_xpon_hw_stop_locked(struct zx_xpon *xpon)
{
	if (!xpon->pon_base)
		return;

	/* Mask PON interrupts and disarm TX immediately */
	writel(0xffffffffU, xpon->pon_base + PON_TOP_INT_MASK);
	zx_xmac_write(xpon, XMAC_INT_EN, 0);
	zx_xpon_hw_set_upstream_enable(xpon, false);
	zx_xpon_hw_set_downstream_enable(xpon, false);
	zx_xpon_hw_set_sn_alloc_enable(xpon, false);
	zx_xpon_hw_set_onu_state(xpon, ZX_XGPON_O1, 0x3ff);
	xpon->hw_initialized = false;
	xpon->phy_ready = false;
	xpon->xgtc_sync = false;
	xpon->rx_active = false;
}

void zx_xpon_hw_poll_counters_locked(struct zx_xpon *xpon)
{
	if (!xpon->hw_initialized)
		return;

	/* Keep XGTC activity counter ticking while synced */
	if (xpon->xgtc_sync)
		xpon->stats.xgtc_rx++;
}

irqreturn_t zx_xpon_irq_thread(int irq, void *data)
{
	struct zx_xpon *xpon = data;
	u8 msg[48];
	u32 top_sta, top_mask, pending, raw_sta = 0, xmac_sta = 0, xmac_en = 0;
	int budget = 32;

	if (!xpon->pon_base)
		return IRQ_NONE;

	top_sta = readl(xpon->pon_base + PON_TOP_INT_STATUS);
	top_mask = readl(xpon->pon_base + PON_TOP_INT_MASK);
	pending = top_sta & ~top_mask;
	if (!pending)
		return IRQ_NONE;

	if (pending & ~PON_TOP_INT_XGMAC) {
		top_mask |= (pending & ~PON_TOP_INT_XGMAC);
		writel(top_mask, xpon->pon_base + PON_TOP_INT_MASK);
	}

	mutex_lock(&xpon->state_lock);
	if (xpon->removing || !xpon->hw_initialized) {
		writel(0xffffffffU, xpon->pon_base + PON_TOP_INT_MASK);
		mutex_unlock(&xpon->state_lock);
		return IRQ_HANDLED;
	}

	if (pending & PON_TOP_INT_XGMAC) {
		xmac_en = zx_xmac_read(xpon, XMAC_INT_EN);
		raw_sta = zx_xmac_read(xpon, XMAC_INT_STA);
		if (raw_sta)
			zx_xmac_write(xpon, XMAC_INT_STA, raw_sta);

		if (raw_sta & XMAC_INT_UTXC_ERR)
			xpon->stats.utxc_err++;

		xmac_sta = raw_sta & xmac_en;
		if (xmac_sta & XMAC_INT_SN_REQ) {
			xpon->stats.sn_grants++;
			xpon->stats.upstream_bursts_tx++;
		}
		if (xmac_sta & XMAC_INT_RG_REQ) {
			xpon->stats.rng_grants++;
			xpon->stats.upstream_bursts_tx++;
		}
		if (xmac_sta & XMAC_INT_BURST_EOP)
			xpon->stats.upstream_bursts_tx++;

		if (xmac_sta & XMAC_INT_LODS) {
			xpon->xgtc_sync = zx_xpon_hw_xgtc_synced(xpon);
			zx_xpon_ploam_on_sync_change_locked(xpon,
							    xpon->xgtc_sync);
		}

		if (xmac_sta & XMAC_INT_DPLM) {
			while (budget-- > 0 &&
			       zx_xpon_hw_read_ploam(xpon, msg) == 0)
				zx_xpon_ploam_handle_rx_locked(xpon, msg);
		}

		if (!xmac_sta &&
		    (readl(xpon->pon_base + PON_TOP_INT_STATUS) & PON_TOP_INT_XGMAC)) {
			writel(0xffffffffU, xpon->pon_base + PON_TOP_INT_MASK);
			xpon->irq_masked_fallback = true;
			dev_warn_once(xpon->dev,
				      "unhandled level-high PON IRQ (top=0x%08x xmac=0x%08x en=0x%08x), falling back to polling\n",
				      top_sta, raw_sta, xmac_en);
		}
	}

	zx_xpon_sync_laser_locked(xpon);
	zx_xpon_leds_update(xpon);
	mutex_unlock(&xpon->state_lock);

	return IRQ_HANDLED;
}
