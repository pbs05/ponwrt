// SPDX-License-Identifier: GPL-2.0-only
/*
 * ZTE ZX279131 Ethernet driver (PP + Switch + SMAC + GEPHY + MDIO)
 */

#include <linux/clk.h>
#include <linux/cpumask.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/hrtimer.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_mdio.h>
#include <linux/of_net.h>
#include <linux/phy.h>
#include <linux/platform_device.h>
#include <linux/prefetch.h>
#include <linux/rcupdate.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>
#include "zx279131_eth.h"

static bool idm_rx_coherent = true;
module_param(idm_rx_coherent, bool, 0644);
MODULE_PARM_DESC(idm_rx_coherent, "Skip CPU cache maintenance on CCI write-coherent IDM RX DMA");

static bool idm_tx_coherent;
module_param(idm_tx_coherent, bool, 0644);
MODULE_PARM_DESC(idm_tx_coherent, "Skip CPU cache maintenance on IDM TX DMA (default: false)");

/* ---------- MDIO ---------- */
static int zx_mdio_read(struct mii_bus *bus, int addr, int reg)
{
	struct zx_eth *eth = bus->priv;
	u32 stat, val;
	int ret;

	mutex_lock(&eth->mdio_lock);
	writel(0, eth->mdio + MDIO_CMD);
	writel(0, eth->mdio + MDIO_STAT);
	writel(0x5800 | ((addr & 0x1f) << 5) | (reg & 0x1f),
	       eth->mdio + MDIO_CMD);

	ret = readl_poll_timeout(eth->mdio + MDIO_STAT, stat, stat & 1,
				 5, 20000);
	val = readl(eth->mdio + MDIO_RDATA) & 0xffff;
	writel(0, eth->mdio + MDIO_STAT);
	writel(readl(eth->mdio + MDIO_CMD) & ~0x4000, eth->mdio + MDIO_CMD);
	mutex_unlock(&eth->mdio_lock);

	return ret ? ret : (int)val;
}

static int zx_mdio_write(struct mii_bus *bus, int addr, int reg, u16 val)
{
	struct zx_eth *eth = bus->priv;
	u32 stat;
	int ret;

	mutex_lock(&eth->mdio_lock);
	writel(0, eth->mdio + MDIO_CMD);
	writel(0, eth->mdio + MDIO_STAT);
	writel(val, eth->mdio + MDIO_WDATA);
	writel(0x5400 | ((addr & 0x1f) << 5) | (reg & 0x1f),
	       eth->mdio + MDIO_CMD);

	ret = readl_poll_timeout(eth->mdio + MDIO_STAT, stat, stat & 1,
				 5, 20000);
	writel(0, eth->mdio + MDIO_STAT);
	writel(readl(eth->mdio + MDIO_CMD) & ~0x4000, eth->mdio + MDIO_CMD);
	mutex_unlock(&eth->mdio_lock);

	return ret;
}

/* ---------- BMU ---------- */
static int zx_bmu_alloc_bp(struct zx_eth *eth, u32 min_free)
{
	unsigned long flags;
	u32 v, free_cnt;
	int i, bp = -1;

	spin_lock_irqsave(&eth->bmu_lock, flags);
	free_cnt = pp_r(eth, PP_BMU_FREE_CNT0) & 0x3fffU;
	if (free_cnt <= min_free) {
		spin_unlock_irqrestore(&eth->bmu_lock, flags);
		if (net_ratelimit())
			dev_warn(eth->dev,
				 "BMU alloc skipped: free0=%u <= reserve=%u\n",
				 free_cnt, min_free);
		return -ENOSPC;
	}
	pp_w(eth, PP_BMU_ALLOC_KICK, 1);
	for (i = 0; i < 2000; i++) {
		if (!(pp_r(eth, PP_BMU_ALLOC_KICK) & 1))
			break;
		cpu_relax();
	}
	if (i < 2000) {
		v = pp_r(eth, PP_BMU_ALLOC_RES);
		if (v & BIT(31)) {
			bp = v & 0xffff;
			pp_w(eth, PP_BMU_ALLOC_KICK, 0);
		}
	}
	spin_unlock_irqrestore(&eth->bmu_lock, flags);

	if (bp < 0 && net_ratelimit())
		dev_warn(eth->dev,
			 "BMU alloc failed: en=0x%x kick=0x%x res=0x%x\n",
			 pp_r(eth, PP_BMU_EN),
			 pp_r(eth, PP_BMU_ALLOC_KICK),
			 pp_r(eth, PP_BMU_ALLOC_RES));

	return bp;
}

static int zx_bmu_free_bp(struct zx_eth *eth, u16 bp, bool jumbo)
{
	unsigned long flags;
	int i;

	spin_lock_irqsave(&eth->bmu_lock, flags);
	if (!eth->bmu_credit) {
		for (i = 0; i < 2000; i++) {
			eth->bmu_credit = (pp_r(eth, PP_BMU_FREE_CREDIT) >> 3) & 0x3f;
			if (eth->bmu_credit)
				break;
			cpu_relax();
		}
		if (!eth->bmu_credit) {
			spin_unlock_irqrestore(&eth->bmu_lock, flags);
			return -EBUSY;
		}
	}
	eth->bmu_credit--;
	pp_w(eth, PP_BMU_FREE_CMD, bp | (jumbo ? BIT(16) : 0));
	spin_unlock_irqrestore(&eth->bmu_lock, flags);
	return 0;
}

static int zx_pp_release_rx_desc(struct zx_eth *eth, int q, u32 cnt, int pool_flag)
{
	u32 stat, cmd;
	int ret;

	if (!cnt)
		return 0;

	ret = readl_poll_timeout_atomic(eth->pp + PP_RX_REL_BUSY, stat,
					!(stat & 1), 0, 5000);
	if (ret)
		return ret;

	cmd = (q & 0x7) | (((q >> 3) & 0x1) << 14) |
	      ((pool_flag & 0x1) << 3) | ((cnt & 0x3ff) << 4);
	pp_w(eth, PP_RX_REL_CMD, cmd);
	pp_w(eth, PP_RX_REL_BUSY, 1);
	return 0;
}

/* ---------- Switch / SMAC / GEPHY ---------- */
static void zx_smac_reset(struct zx_eth *eth, u32 mask)
{
	u32 v = sw_r(eth, SW_MAC_RST);

	sw_w(eth, SW_MAC_RST, v & ~mask);
	udelay(100);
	sw_w(eth, SW_MAC_RST, v | mask);
	udelay(100);
}

static void zx_smac_init_port(struct zx_eth *eth, int p, u32 cfg)
{
	u32 base = SW_SMAC_PORT(p);
	u32 v, half;
	int i;

	if (!cfg)
		cfg = 0x00706202;
	eth->smac_cfg[p] = cfg;

	sw_w(eth, base + 0x000, cfg);
	sw_w(eth, base + 0x008, 0x80000001);
	sw_w(eth, base + 0x0e0, 0x00011200);
	sw_w(eth, base + 0xd00, sw_r(eth, base + 0xd00) | 0x2);
	sw_w(eth, base + 0xd30, sw_r(eth, base + 0xd30) | 0x20);

	half = sw_r(eth, SW_SMAC_HALF_MODE);
	if (cfg & BIT(13))
		half &= ~BIT(p);
	else
		half |= BIT(p);
	sw_w(eth, SW_SMAC_HALF_MODE, half);

	for (i = 0; i < 1000; i++) {
		v = sw_r(eth, SW_SMAC_ACK_ST(p));
		if (v & 1) {
			sw_w(eth, SW_SMAC_ACK_WR(p), 1);
			break;
		}
		udelay(10);
	}
}

static void zx_smac_config_speed(struct zx_eth *eth, int p, int speed, int duplex)
{
	u32 base = SW_SMAC_PORT(p);
	u32 cfg = sw_r(eth, base);
	u32 old_full = cfg & BIT(13);

	if (speed == 2) {
		/* 1000M */
		cfg &= ~BIT(15);
	} else if (speed == 1) {
		/* 100M */
		cfg |= BIT(15) | BIT(14);
	} else {
		/* 10M */
		cfg = (cfg & ~BIT(14)) | BIT(15);
	}
	if (duplex)
		cfg |= BIT(13);
	else
		cfg &= ~BIT(13);

	sw_w(eth, base, cfg);
	if ((cfg & BIT(13)) != old_full) {
		zx_smac_reset(eth, BIT(p));
		zx_smac_init_port(eth, p, cfg);
	}
	sw_w(eth, base, sw_r(eth, base) | 0x3);
}

static int zx_sqmg_set_ram(struct zx_eth *eth, u32 q, u32 type, u32 d0, u32 d1, u32 d2)
{
	u32 stat;
	int ret;

	ret = readl_poll_timeout(eth->sw + SW_SQMG_RAM_STAT, stat,
				 stat & 1, 1, 5000);
	if (ret)
		return ret;
	sw_w(eth, SW_SQMG_RAM_CMD, (q & 0x3fffffU) | ((type & 0x1fU) << 22));
	sw_w(eth, SW_SQMG_RAM_D2, d2);
	sw_w(eth, SW_SQMG_RAM_D1, d1);
	sw_w(eth, SW_SQMG_RAM_D0, d0);
	return readl_poll_timeout(eth->sw + SW_SQMG_RAM_STAT, stat,
				  stat & 1, 1, 5000);
}

static void zx_hw_reset_and_clks(struct zx_eth *eth)
{
	if (eth->topcrm) {
		u32 v = readl(eth->topcrm + 0x4c);

		writel(v | 0x7e00, eth->topcrm + 0x4c);
		mdelay(1);
	}

	if (eth->pon) {
		sw_w(eth, SW_MAC_RST, 0);
		writel(0, eth->pon + 0x240004);
		udelay(800);
		sw_w(eth, SW_MAC_RST, 0xffffffff);
		writel(0xffffffff, eth->pon + 0x240004);
		udelay(400);
	}

	sw_w(eth, 0x20080, 4);
	sw_w(eth, 0x008, 0xffffffff);
	sw_w(eth, 0x00c, 0x1ff);
	pp_w(eth, 0x0128, 0x3e00);
	mdelay(2);

	if (eth->pon) {
		writel(0, eth->pon + 0x18);
		udelay(1000);
	}
}

static void zx_switch_init(struct zx_eth *eth)
{
	u32 efuse_mode = 0;
	int i;

	sw_w(eth, SW_SPA_CFG0, 0xffffffff);
	sw_w(eth, SW_SPA_CFG1, 0xffffffff);
	sw_w(eth, SW_SPA_CFG2, 0xffffffff);
	sw_w(eth, 0x14008, 0x0000007dU);
	sw_w(eth, 0x14898, 0xfffffdffU);
	sw_w(eth, 0x1489c, 0xffffffffU);
	sw_w(eth, 0x148a0, 0x000003fdU);
	sw_w(eth, 0x14020, 0U);
	sw_w(eth, 0x1402c, 0x00fac688U);
	sw_w(eth, 0x14030, 0x00fac688U);
	sw_w(eth, 0x14034, 0U);
	sw_w(eth, 0x14038, 0x00fac688U);
	sw_w(eth, 0x1403c, 0U);
	sw_w(eth, 0x14040, 0U);
	sw_w(eth, 0x14044, 0U);
	for (i = 0; i < 9; i++)
		sw_w(eth, 0x140d0 + i * 4, 0);
	for (i = 0; i < 9; i++) {
		u32 base = 0x1411c + i * 16;

		sw_w(eth, base + 0x0, 0x55555555U);
		sw_w(eth, base + 0x4, 0x55555555U);
		sw_w(eth, base + 0x8, 0x55555515U);
		sw_w(eth, base + 0xc, 0x10041545U);
	}
	sw_w(eth, 0x1477c, 0x55555555U);
	sw_w(eth, 0x14780, 0x55555555U);
	sw_w(eth, 0x14784, 0x55555515U);
	sw_w(eth, 0x14788, 0x10041505U);

	/* BRG init (from U-Boot + plat.ko + tm.ko DOPC port 0 forward) */
	sw_w(eth, SW_BRG_EN, 0x002003ff);
	sw_w(eth, SW_BRG_CFG340, 0x3d5ff7ff);
	sw_w(eth, SW_BRG_CFG344, 0x0000001e);
	sw_w(eth, SW_BRG_CFG380, 0x0000031f);
	sw_w(eth, SW_BRG_CFG63C, 0xaaaaaaaa);
	sw_w(eth, SW_BRG_CFG1C0, 0x000000ff);
	sw_w(eth, SW_BRG_CFG1C4, 0x00055555);
	sw_w(eth, SW_BRG_AGING, 0x000bf874);
	sw_w(eth, SW_BRG_CFG2C0, 0xfffffcfe);
	sw_w(eth, SW_BRG_CFG300, 0x00ffffff);
	sw_w(eth, SW_BRG_CFG304, 0xffffffff);
	sw_w(eth, SW_BRG_CFG50, 0xffffffff);
	sw_w(eth, SW_BRG_CFG14, 0x01000000);
	sw_w(eth, SW_BRG_CFG1C, 0x00078001);
	sw_w(eth, SW_BRG_CFG8, 0x00260000);

	/*
	 * Isolate physical ports 1..4 from each other so all L2 switching
	 * goes through Linux bridge/netdev, allowing any port to serve as WAN.
	 * Keep Port 0 (PP_DOPC) able to forward offloaded downstream frames to ports 1..4 and 8..9.
	 * Restrict IDM Ports 8..9 to forward only to Port 0 (PP_CLA).
	 */
	sw_w(eth, SW_BRG_ISOLATE(0), 0x31e);
	for (i = 1; i <= ZX_NR_PORTS; i++)
		sw_w(eth, SW_BRG_ISOLATE(i), 0x001);
	sw_w(eth, SW_BRG_ISOLATE(7), 0x001);
	sw_w(eth, SW_BRG_ISOLATE(8), 0x001);
	sw_w(eth, SW_BRG_ISOLATE(9), 0x001);

	/* SDET & SADM (matches tm_switch_sdet_initial & tm_switch_sadm_initial) */
	sw_w(eth, 0x04000, 0x3000000cU);
	sw_w(eth, 0x04250, 0x30003000U);
	sw_w(eth, 0x04254, 0x30003000U);
	for (i = 0; i < 7; i++)
		sw_w(eth, 0x04200 + i * 4, 0x01ff05ffU);
	sw_w(eth, 0x18000, sw_r(eth, 0x18000) | 0x21U);
	sw_w(eth, 0x1800c, 0x0ee6b280U);

	/* SQMG (2048-cell shared internal SRAM + 3000-cell outram across LAN/PON queues) */
	sw_w(eth, 0x2002c, sw_r(eth, 0x2002c) & ~0x1U);
	sw_w(eth, 0x20030, 0x00000060U);
	sw_w(eth, SW_SQMG_CFG34, 1U);
	sw_w(eth, SW_SQMG_CFG38, 1U);
	sw_w(eth, 0x2003c, 0U);
	sw_w(eth, SW_SQMG_CFG40, 0x800U);
	sw_w(eth, SW_SQMG_CFG44, 0x800U);
	sw_w(eth, 0x20048, 0U);
	sw_w(eth, 0x2004c, 0x780U);
	sw_w(eth, 0x20060, 0x780U);
	sw_w(eth, 0x20064, 0x780U);
	sw_w(eth, 0x20068, 0U);
	sw_w(eth, SW_SQMG_CFG6C, 0xbb8U);
	for (i = 0; i < 10; i++) {
		int prio;

		for (prio = 0; prio < 8; prio++) {
			u32 q = (u32)(i * 8 + prio);
			u32 inram = 0, outram = 0;

			if ((i >= 1 && i <= 4) || i == 7) {
				inram = 0x40U | (0x780U << 13);
				outram = 0xbb8U;
			} else if (i >= 8) {
				inram = 0x40U | (0x400U << 13);
				outram = 0x400U;
			}
			zx_sqmg_set_ram(eth, q, 2, inram, 0, 0);
			zx_sqmg_set_ram(eth, q, 0, outram, 0, 0);
		}
	}
	sw_w(eth, 0x20078, 0x7fU);

	/* SSCH scheduler (queue_aging_en | dwrr_enable, 24B L1 overhead) */
	sw_w(eth, 0x24024, 0x18U);
	sw_w(eth, 0x24028, 0x400U);
	sw_w(eth, 0x24000, (sw_r(eth, 0x24000) & ~0x3U) | BIT(12) | BIT(1));

	sw_w(eth, SW_SIPC_CFG, 0x20000031);
	sw_w(eth, SW_INT_MASK, 0xffffffff);
	sw_w(eth, SW_CFG48, 0);
	sw_w(eth, 0x230, 0x800);
	sw_w(eth, 0x38034, (sw_r(eth, 0x38034) & 0x3U) | 0x4U);

	/* DPA downstream protocol parser (matches tm_switch_dpa_initial for PON -> CLA) */
	sw_w(eth, 0x30020, 0);
	sw_w(eth, 0x30080, 0);
	sw_w(eth, 0x30084, 0);
	sw_w(eth, 0x30000, 0xffffffffU);
	sw_w(eth, 0x30004, 0xffffffffU);
	sw_w(eth, 0x30008, 0x0000007fU);

	sw_w(eth, SW_SMAC_HALF_MODE, 0);
	for (i = 0; i < 7; i++) {
		sw_w(eth, SW_SMAC_PORT(i) + 0x10c, 0xffffffffU);
		sw_w(eth, SW_SMAC_PORT(i) + 0x110, 0xffffffffU);
	}
	for (i = 0; i < ZX_NR_PORTS; i++) {
		u32 m = sw_r(eth, SW_SMAC_MODE(i));
		sw_w(eth, SW_SMAC_MODE(i), (m & 0xfc7fffff) | 0x00800000);
		zx_smac_reset(eth, BIT(i));
		zx_smac_init_port(eth, i, 0x0070e203);
		sw_w(eth, SW_SMAC_PORT(i), sw_r(eth, SW_SMAC_PORT(i)) & ~0x3);
		eth->phy_state[i] = -1;
	}

	if (eth->efuse) {
		writel(1, eth->efuse);
		efuse_mode = (readl(eth->efuse + 0x21c) >> 24) & 0x3;
	}
	for (i = 0; i < ZX_NR_PORTS; i++) {
		int bmcr;

		zx_mdio_write(eth->mii, eth->phy_addr[i], 0x10, 0xb640);
		zx_mdio_write(eth->mii, eth->phy_addr[i], 0x11,
			      (efuse_mode == 1 || efuse_mode == 2) ? 0x1c : 0x18);
		zx_mdio_write(eth->mii, eth->phy_addr[i], 0x18, 0x0005);
		zx_mdio_read(eth->mii, eth->phy_addr[i], 0x19);
		/* Clear MII BMCR_PDOWN left by U-Boot do_bootzpon and restart autoneg */
		bmcr = zx_mdio_read(eth->mii, eth->phy_addr[i], MII_BMCR);
		if (bmcr >= 0)
			zx_mdio_write(eth->mii, eth->phy_addr[i], MII_BMCR,
				      ((u16)bmcr & ~BMCR_PDOWN) | BMCR_ANENABLE | BMCR_ANRESTART);
	}
}

static void zx_phy_poll_work(struct work_struct *work)
{
	struct zx_eth *eth = container_of(work, struct zx_eth, phy_work.work);
	bool any_running = false;
	int i;

	for (i = 0; i < ZX_NR_PORTS; i++) {
		struct zx_port *zp = eth->ports[i];
		int st, spd, dpx, key;

		if (!zp || !netif_running(zp->ndev)) {
			if (eth->phy_state[i] != -1) {
				eth->phy_state[i] = -1;
				sw_w(eth, SW_SMAC_PORT(i),
				     sw_r(eth, SW_SMAC_PORT(i)) & ~0x3);
			}
			if (zp) {
				zp->speed = SPEED_UNKNOWN;
				zp->duplex = DUPLEX_UNKNOWN;
				if (netif_carrier_ok(zp->ndev))
					netif_carrier_off(zp->ndev);
			}
			continue;
		}
		any_running = true;

		zx_mdio_read(eth->mii, eth->phy_addr[i], 0x19);
		st = zx_mdio_read(eth->mii, eth->phy_addr[i], 0x1a);
		if (st < 0 || !(st & 0x40)) {
			if (eth->phy_state[i] != -1) {
				eth->phy_state[i] = -1;
				zp->speed = SPEED_UNKNOWN;
				zp->duplex = DUPLEX_UNKNOWN;
				sw_w(eth, SW_SMAC_PORT(i),
				     sw_r(eth, SW_SMAC_PORT(i)) & ~0x3);
				if (netif_carrier_ok(zp->ndev))
					netif_carrier_off(zp->ndev);
				zx279131_pp_offload_flush_dev(eth, zp->ndev);
				netdev_info(zp->ndev, "link down\n");
			}
			continue;
		}

		key = st & 0x380;
		if (key != eth->phy_state[i]) {
			spd = (st >> 8) & 0x3;
			dpx = (st >> 7) & 0x1;
			if (spd != 3) {
				zx_smac_config_speed(eth, i, spd, dpx);
				eth->phy_state[i] = key;
				zp->speed = (spd == 2) ? SPEED_1000 :
					    (spd == 1) ? SPEED_100 : SPEED_10;
				zp->duplex = dpx ? DUPLEX_FULL : DUPLEX_HALF;
				if (!netif_carrier_ok(zp->ndev))
					netif_carrier_on(zp->ndev);
				netdev_info(zp->ndev,
					    "link up (%s %s)\n",
					    spd == 2 ? "1000M" :
					    spd == 1 ? "100M" : "10M",
					    dpx ? "full" : "half");
			}
		} else {
			sw_w(eth, SW_SMAC_PORT(i),
			     sw_r(eth, SW_SMAC_PORT(i)) | 0x3);
			if (!netif_carrier_ok(zp->ndev))
				netif_carrier_on(zp->ndev);
		}
	}

	if (any_running)
		schedule_delayed_work(&eth->phy_work, msecs_to_jiffies(1000));
}

/* ---------- PP Init / TX Reclaim / NAPI / TX ---------- */
static void zx_usch_write_ram(struct zx_eth *eth, u32 ramid, u32 addr, u32 d0)
{
	u32 stat;

	readl_poll_timeout(eth->pp + 0x1c018, stat, stat & 1, 1, 5000);
	pp_w(eth, 0x1c014, ((ramid & 0x1fU) << 22) | (addr & 0xfffffU));
	readl_poll_timeout(eth->pp + 0x1c018, stat, stat & 1, 1, 5000);
	pp_w(eth, 0x1c01c, d0);
}

static void zx_pp_init(struct zx_eth *eth)
{
	int q, i;
	u32 stat;

	pp_w(eth, PP_INT_MASK, 0xffffffff);

	/* TPIDs (matches tm_pp_reg_initial) */
	pp_w(eth, 0x000a0, 0x8100);
	pp_w(eth, 0x000a4, 0x9100);
	pp_w(eth, 0x000a8, 0x88a8);
	pp_w(eth, 0x000ac, 0x9200);
	for (i = 4; i < 8; i++)
		pp_w(eth, 0x000a0 + i * 4, 0x8100);

	/* RED queue config (matches tm.ko tm_pp_red_initial & plat.ko pp_red_init;
	 * always write P3..P1 before P0 since P0 triggers indirect RAM commit).
	 */
	for (q = 0; q < 0x108; q++) {
		u32 p0 = (q < 8) ? ((2047U << 11) | 64U) : ((3072U << 11) | 32U);

		readl_poll_timeout(eth->pp + PP_RED_BUSY, stat, stat & 1, 1, 5000);
		pp_w(eth, PP_RED_CMD, q);
		pp_w(eth, PP_RED_P3, 0);
		pp_w(eth, PP_RED_P2, 0);
		pp_w(eth, PP_RED_P1, 0);
		pp_w(eth, PP_RED_P0, p0);
	}
	for (q = 0; q < 0x108; q++) {
		readl_poll_timeout(eth->pp + PP_RED_BUSY, stat, stat & 1, 1, 5000);
		pp_w(eth, PP_RED_CMD, 0x00800000U | q);
		pp_w(eth, PP_RED_P3, 0);
		pp_w(eth, PP_RED_P2, 0);
		pp_w(eth, PP_RED_P1, 0);
		pp_w(eth, PP_RED_P0, (512U << 13) | 32U);
	}
	for (q = 0; q < 0x100; q++) {
		readl_poll_timeout(eth->pp + PP_RED_BUSY, stat, stat & 1, 1, 5000);
		pp_w(eth, PP_RED_CMD, 0x01000000U | q);
		pp_w(eth, PP_RED_P3, 0x00000020U);
		pp_w(eth, PP_RED_P2, 0x00100200U);
		pp_w(eth, PP_RED_P1, 0x0100ff80U);
		pp_w(eth, PP_RED_P0, 0xff803fffU);
	}
	for (q = 0; q < 9; q++) {
		readl_poll_timeout(eth->pp + PP_RED_BUSY, stat, stat & 1, 1, 5000);
		pp_w(eth, PP_RED_CMD, 0x01800000U | q);
		pp_w(eth, PP_RED_P3, 0);
		pp_w(eth, PP_RED_P2, 0);
		pp_w(eth, PP_RED_P1, 0);
		pp_w(eth, PP_RED_P0, (3072U << 12) | 64U);
	}
	pp_w(eth, 0x0c040, 0x000003ffU);
	pp_w(eth, 0x0c070, 0x00001fffU);
	pp_w(eth, 0x0c074, (0x3fffU << 15) | 0x1fffU);
	pp_w(eth, 0x0c004, 0x0000001eU);
	pp_w(eth, 0x0c060, 0x00000007U);

	/* CLA (enable dn_unicast_ctrl | dn_multicast_ctrl | dn_broadcast_ctrl for CPU trap) */
	pp_w(eth, PP_CLA_CFG0, 0x00037892U);
	pp_w(eth, PP_CLA_CFG1, 0x2);
	pp_w(eth, PP_CLA_CFG2, 0x7fff479eU);
	pp_w(eth, PP_CLA_EN, 0x1);
	pp_w(eth, 0x04134, 0xe0000000U); /* Downstream OMCI -> CPU queue 7 (Ring 15) */
	pp_w(eth, 0x04488, 0x7fff7fffU); /* Upstream MTU */

	/* UADM & QMG */
	pp_w(eth, 0x08044, 0x00fac688U);
	pp_w(eth, 0x08040, 0x00fac688U);
	pp_w(eth, 0x08048, 0x0ee6b280U);
	pp_w(eth, 0x08000, pp_r(eth, 0x08000) | 0x1U);
	pp_w(eth, 0x14004, pp_r(eth, 0x14004) & ~0x1U);

	/* USCH (Upstream PON/OMCI scheduler, matches tm_pp_usch_initial + sw_qos_init) */
	pp_w(eth, 0x1c028, 0x00001869U);
	pp_w(eth, 0x1c024, 0x00000014U);
	pp_w(eth, 0x1c004, 0x05f5e100U);
	for (i = 0; i < 32; i++) {
		pp_w(eth, 0x1c380 + i * 4, 0x000000ffU);
		zx_usch_write_ram(eth, 5, i, 0x000fffffU);
		zx_usch_write_ram(eth, 6, i, 0x000fffffU);
		zx_usch_write_ram(eth, 0, i, 0);
		zx_usch_write_ram(eth, 7, i, 0);
	}
	for (i = 0; i < 128; i++)
		zx_usch_write_ram(eth, 8, i, 0x00000100U);
	for (q = 0; q < 256; q++) {
		zx_usch_write_ram(eth, 1, q, 0x00000100U);
		zx_usch_write_ram(eth, 2, q, 0x000fffffU);
		zx_usch_write_ram(eth, 3, q, 0x000fffffU);
	}
	pp_w(eth, 0x1c000, 0x00000046U);

	/* UOPC (Upstream PON output port controller: mode 4 = 8 T-CONTs x 8 queues, burst_num=6) */
	pp_w(eth, 0x20000, (pp_r(eth, 0x20000) & ~0x7U) | 0x4U);
	pp_w(eth, 0x2004c, 0x00000006U);
	pp_w(eth, 0x200b4, 0x00000041U);

	/* PP_PM G.988 mode mapping */
	pp_w(eth, 0x2c054, 1U);
	pp_w(eth, 0x2c058, 2U);
	pp_w(eth, 0x2c05c, 3U);

	/* BMU */
	pp_w(eth, PP_BMU_EN, 0);
	pp_w(eth, PP_BMU_CFG0, 0x0104c040);
	pp_w(eth, PP_BMU_CFG1, 0x0104c040);
	pp_w(eth, PP_BMU_LIMIT0, 0x017fU);
	pp_w(eth, PP_BMU_LIMIT1, 0x000fU);

	for (i = 0; i < ZX_BP_NORMAL_NUM; i++)
		eth->bp_tbl0_va[i] = cpu_to_be16(i);
	for (i = 0; i < ZX_BP_JUMBO_NUM; i++)
		eth->bp_tbl1_va[i] = cpu_to_be16(i);
	wmb();

	dma_sync_single_for_device(eth->dev, eth->pool0_pa, eth->pool_size,
				   DMA_FROM_DEVICE);

	pp_w(eth, PP_BP_TBL0_PA, (u32)eth->bp_tbl0_pa);
	pp_w(eth, PP_BP_TBL1_PA, (u32)eth->bp_tbl1_pa);
	pp_w(eth, PP_BP_POOL0_PA, (u32)eth->pool0_pa);
	pp_w(eth, PP_BP_POOL1_PA, (u32)(eth->pool0_pa + ZX_BP_NORMAL_NUM * ZX_BP_STRIDE));
	pp_w(eth, PP_BP_STRIDE_REG, (ZX_BP_STRIDE << 16) | ZX_BP_STRIDE);
	pp_w(eth, PP_RX_RING_PA, (u32)eth->rx_rings_pa);

	pp_w(eth, PP_BMU_CFG48, (u32)ZX_BP_NORMAL_NUM << 16);
	pp_w(eth, PP_BMU_CFG4C, (u32)ZX_BP_JUMBO_NUM << 16);
	pp_w(eth, PP_BMU_ALLOC_KICK, 0);

	/* DMA */
	pp_w(eth, PP_DMA_CFG, 0x003f6564);
	pp_w(eth, PP_DMA_CFG04, 0x7f);
	pp_w(eth, PP_DMA_INT_EN, 0xffffffff);
	pp_w(eth, PP_DMA_CFG28, 1);
	pp_w(eth, PP_DMA_CFG2C, 1);
	pp_w(eth, PP_DMA_CFG30, 0x4e20);
	pp_w(eth, PP_DMA_CFG34, 0x80);
	pp_w(eth, PP_DMA_CFG20, 0x40);
	pp_w(eth, PP_DMA_CFG24, 0x40);
	pp_w(eth, PP_DMA_CFG3C, 0x00400040);
	pp_w(eth, PP_DMA_TX0_PA, (u32)eth->tx0_pa);
	pp_w(eth, PP_DMA_TX1_PA, (u32)eth->tx1_pa);

	memset(eth->rx_rings_va, 0, 16 * ZX_RX_RING_DEPTH * sizeof(struct zx_pp_rx_desc));
	memset((u8 *)eth->rings_va + 0x00100000, 0, 0x00100000);
	memset(eth->tx0_va, 0, ZX_TX_RING_DEPTH * sizeof(struct zx_pp_tx_desc));
	memset(eth->tx1_va, 0, ZX_TX_RING_DEPTH * sizeof(struct zx_pp_tx_desc));
	wmb();

	for (q = 0; q < 16; q++)
		eth->rx_idx[q] = 0;
	eth->tx0_idx = 0;
	eth->tx0_inflight = 0;
	eth->tx1_idx = 0;
	eth->tx1_inflight = 0;
	eth->tx0_stopped = false;
	eth->tx1_stopped = false;
	eth->tx0_pending_kick = false;
	eth->tx1_pending_kick = false;
	eth->bmu_credit = 0;

	pp_w(eth, PP_BMU_EN, 1);
}

static struct zx_eth *zx_eth_singleton;
static DEFINE_MUTEX(zx_eth_pon_lock);

struct zx_eth *zx279131_eth_get_singleton(void)
{
	return READ_ONCE(zx_eth_singleton);
}

static void zx_tx_set_pon_queue(struct zx_eth *eth, bool stop)
{
	const struct zx279131_pon_pp_ops *ops;

	rcu_read_lock();
	ops = rcu_dereference(eth->pon_ops);
	if (ops && ops->set_tx_queue)
		ops->set_tx_queue(READ_ONCE(eth->pon_priv), stop);
	rcu_read_unlock();
}

static void zx_tx_set_queues(struct zx_eth *eth, bool wake)
{
	int i;

	for (i = 0; i < ZX_NR_PORTS; i++) {
		struct zx_port *zp = eth->ports[i];

		if (!zp || !netif_running(zp->ndev))
			continue;
		if (wake)
			netif_wake_queue(zp->ndev);
		else
			netif_stop_queue(zp->ndev);
	}
}

static void zx_tx_reclaim_locked(struct zx_eth *eth)
{
	u16 done0, done;

	done0 = pp_r(eth, PP_DMA_TX0_DONE) & 0xffff;
	done = pp_r(eth, PP_DMA_TX1_DONE) & 0xffff;

	if (done0) {
		if (done0 <= eth->tx0_inflight)
			eth->tx0_inflight -= done0;
		else
			eth->tx0_inflight = 0;
	}

	if (done) {
		if (done <= eth->tx1_inflight)
			eth->tx1_inflight -= done;
		else
			eth->tx1_inflight = 0;
	}

	if (eth->tx0_stopped && eth->tx0_inflight <= ZX_TX_WAKE_THRESH) {
		eth->tx0_stopped = false;
		zx_tx_set_pon_queue(eth, false);
	}

	if (eth->tx1_stopped && eth->tx1_inflight <= ZX_TX_WAKE_THRESH) {
		eth->tx1_stopped = false;
		zx_tx_set_queues(eth, true);
	}
}

static void zx_tx_reclaim(struct zx_eth *eth)
{
	unsigned long flags;

	spin_lock_irqsave(&eth->tx_lock, flags);
	if (eth->tx0_inflight || eth->tx1_inflight ||
	    eth->tx0_stopped || eth->tx1_stopped)
		zx_tx_reclaim_locked(eth);
	spin_unlock_irqrestore(&eth->tx_lock, flags);
}

static enum hrtimer_restart zx_tx_timer_fn(struct hrtimer *t)
{
	struct zx_eth *eth = container_of(t, struct zx_eth, tx_timer);
	unsigned long flags;
	bool keep;

	spin_lock_irqsave(&eth->tx_lock, flags);
	zx_tx_reclaim_locked(eth);
	keep = (eth->tx0_stopped || eth->tx1_stopped) &&
	       eth->open_cnt > 0;
	spin_unlock_irqrestore(&eth->tx_lock, flags);

	if (keep) {
		hrtimer_forward_now(t, ns_to_ktime(ZX_TX_TIMER_NS));
		return HRTIMER_RESTART;
	}
	return HRTIMER_NORESTART;
}

static int zx_pp_rx_queue(struct zx_eth *eth, int q, int budget)
{
	struct zx_pp_rx_desc *ring = (struct zx_pp_rx_desc *)
		((u8 *)eth->rx_rings_va + q * ZX_RX_RING_DEPTH * sizeof(*ring));
	u32 idx = eth->rx_idx[q];
	u32 rel0 = 0, rel1 = 0;
	int done = 0;

	while (done < budget) {
		struct zx_pp_rx_desc *d = &ring[idx];
		struct zx_port *zp;
		struct net_device *ndev;
		struct sk_buff *skb;
		u32 w0 = READ_ONCE(d->w0);
		u32 w1 = READ_ONCE(d->w1);
		u32 w2 = READ_ONCE(d->w2);
		u32 w3 = READ_ONCE(d->w3);
		u16 bp = (w2 >> 2) & 0xffff;
		u16 len = (w2 >> 18) & 0x3fff;
		bool jumbo = (w3 >> 30) & 1;
		u32 max_bp = jumbo ? ZX_BP_JUMBO_NUM : ZX_BP_NORMAL_NUM;
		u32 pool_idx = jumbo ? (ZX_BP_NORMAL_NUM + bp) : bp;
		int src_port = (int)((w1 >> 3) & 0x1f) - 1;

		bool from_pon = (w3 & BIT(0)) || (q >= 8);

		idx = (idx + 1) & (ZX_RX_RING_DEPTH - 1);
		done++;

		if (w2 & BIT(1))
			rel1++;
		else
			rel0++;

		if (bp >= max_bp || !len || len > 2016) {
			if (bp < max_bp)
				zx_bmu_free_bp(eth, bp, jumbo);
			continue;
		}

		if (w1 & BIT(2)) {
			const struct zx279131_pon_pp_ops *ops;

			dma_sync_single_for_cpu(eth->dev,
						eth->pool0_pa + (phys_addr_t)pool_idx * ZX_BP_STRIDE,
						ALIGN(ZX_PKT_HEADROOM + len, 64),
						DMA_FROM_DEVICE);
			rcu_read_lock();
			ops = rcu_dereference(eth->pon_ops);
			if (ops && ops->rx_omci) {
				u8 *src = (u8 *)eth->pool0_va + (size_t)pool_idx * ZX_BP_STRIDE + ZX_PKT_HEADROOM;
				u16 gem_id = (u16)((w1 >> 8) & 0xffff);

				ops->rx_omci(READ_ONCE(eth->pon_priv), src, len, gem_id);
			}
			rcu_read_unlock();
			zx_bmu_free_bp(eth, bp, jumbo);
			continue;
		}

		if (from_pon || src_port < 0 || src_port >= ZX_NR_PORTS || !eth->ports[src_port]) {
			const struct zx279131_pon_pp_ops *ops;
			bool handled = false;

			rcu_read_lock();
			ops = rcu_dereference(eth->pon_ops);
			if (ops && ops->rx_data) {
				u8 *src = (u8 *)eth->pool0_va + (size_t)pool_idx * ZX_BP_STRIDE + ZX_PKT_HEADROOM;

				dma_sync_single_for_cpu(eth->dev,
							eth->pool0_pa + (phys_addr_t)pool_idx * ZX_BP_STRIDE,
							ALIGN(ZX_PKT_HEADROOM + len, 64),
							DMA_FROM_DEVICE);
				ops->rx_data(READ_ONCE(eth->pon_priv), &eth->napi,
					     src, len, src_port, w0, w1, w2, w3);
				handled = true;
			}
			rcu_read_unlock();
			if (!handled)
				dev_warn_ratelimited(eth->dev,
						     "RX unhandled pkt (q=%d from_pon=%d src_port=%d w0=0x%08x w1=0x%08x w2=0x%08x w3=0x%08x)\n",
						     q, from_pon, src_port, w0, w1, w2, w3);
			zx_bmu_free_bp(eth, bp, jumbo);
			continue;
		}

		zp = eth->ports[src_port];
		ndev = zp->ndev;
		if (!netif_running(ndev)) {
			zx_bmu_free_bp(eth, bp, jumbo);
			continue;
		}

		dma_sync_single_for_cpu(eth->dev,
					eth->pool0_pa + (phys_addr_t)pool_idx * ZX_BP_STRIDE,
					ALIGN(ZX_PKT_HEADROOM + len, 64),
					DMA_FROM_DEVICE);

		skb = netdev_alloc_skb_ip_align(ndev, len);
		if (skb) {
			u8 *src = (u8 *)eth->pool0_va + (size_t)pool_idx * ZX_BP_STRIDE + ZX_PKT_HEADROOM;

			skb_put_data(skb, src, len);
			skb->protocol = eth_type_trans(skb, ndev);
			ndev->stats.rx_packets++;
			ndev->stats.rx_bytes += len;
			napi_gro_receive(&eth->napi, skb);
		} else {
			ndev->stats.rx_dropped++;
		}

		zx_bmu_free_bp(eth, bp, jumbo);
	}

	eth->rx_idx[q] = idx;
	if (rel0)
		zx_pp_release_rx_desc(eth, q, rel0, 0);
	if (rel1)
		zx_pp_release_rx_desc(eth, q, rel1, 1);
	return done;
}

static int zx_eth_poll(struct napi_struct *napi, int budget)
{
	struct zx_eth *eth = container_of(napi, struct zx_eth, napi);
	int total = 0, q;

	for (q = 7; q >= 0 && total < budget; q--) {
		u32 reg = pp_r(eth, PP_DMA_RX_CNT(q));
		u32 pon_cnt = (reg >> 16) & 0xffff;
		u32 sw_cnt = reg & 0xffff;
		int take;

		if (pon_cnt && total < budget) {
			take = min_t(int, pon_cnt, budget - total);
			total += zx_pp_rx_queue(eth, 8 + q, take);
		}
		if (sw_cnt && total < budget) {
			take = min_t(int, sw_cnt, budget - total);
			total += zx_pp_rx_queue(eth, q, take);
		}
	}

	zx_tx_reclaim(eth);

	if (total < budget && napi_complete_done(napi, total)) {
		unsigned long flags;

		local_irq_save(flags);
		pp_w(eth, PP_INT_MASK, pp_r(eth, PP_INT_MASK) & ~0x3U);
		local_irq_restore(flags);
	}

	return total;
}

static irqreturn_t zx_eth_irq(int irq, void *dev_id)
{
	struct zx_eth *eth = dev_id;
	u32 stat = pp_r(eth, PP_INT_STAT);
	u32 mask = pp_r(eth, PP_INT_MASK);

	if (!(stat & 0x3 & ~mask))
		return IRQ_NONE;

	pp_w(eth, PP_INT_MASK, mask | 0x7U);
	napi_schedule(&eth->napi);
	return IRQ_HANDLED;
}

static netdev_tx_t zx_port_xmit(struct sk_buff *skb, struct net_device *ndev)
{
	struct zx_port *zp = netdev_priv(ndev);
	struct zx_eth *eth = zp->eth;
	struct zx_pp_tx_desc *d;
	unsigned long flags;
	u8 *dst;
	u32 len, pad_len;
	int bp;

	if (skb->len > 2000) {
		ndev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	spin_lock_irqsave(&eth->tx_lock, flags);
	if (eth->tx1_inflight >= ZX_TX_RECLAIM_THRESH)
		zx_tx_reclaim_locked(eth);

	if (eth->tx1_inflight >= ZX_TX_STOP_THRESH) {
		eth->tx1_stopped = true;
		zx_tx_set_queues(eth, false);
		if (!hrtimer_active(&eth->tx_timer))
			hrtimer_start(&eth->tx_timer,
				      ns_to_ktime(ZX_TX_TIMER_NS),
				      HRTIMER_MODE_REL);
		spin_unlock_irqrestore(&eth->tx_lock, flags);
		return NETDEV_TX_BUSY;
	}

	bp = zx_bmu_alloc_bp(eth, 0x190U);
	if (bp < 0 || bp >= ZX_BP_NORMAL_NUM) {
		spin_unlock_irqrestore(&eth->tx_lock, flags);
		ndev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	len = skb->len;
	pad_len = max_t(u32, len, 64);
	dst = (u8 *)eth->pool0_va + bp * ZX_BP_STRIDE + ZX_PKT_HEADROOM;
	skb_copy_bits(skb, 0, dst, len);
	if (pad_len > len)
		memset(dst + len, 0, pad_len - len);

	dma_sync_single_for_device(eth->dev,
				   eth->pool0_pa + (phys_addr_t)bp * ZX_BP_STRIDE,
				   ALIGN(ZX_PKT_HEADROOM + pad_len, 64),
				   DMA_TO_DEVICE);

	d = &eth->tx1_va[eth->tx1_idx];
	eth->tx1_idx = (eth->tx1_idx + 1) & (ZX_TX_RING_DEPTH - 1);

	d->w0 = 0x8000;
	d->w1 = 0xa0000000;
	d->w2 = (u32)bp << 16;
	d->w3 = 0x20000001 |
		(((u32)(zp->port + 1) & 0x1f) << 2) |
		((ZX_PKT_HEADROOM & 0x3f) << 9) |
		((pad_len & 0x3fff) << 15);
	d->w4 = 1;
	d->w5 = 0;
	d->w6 = 4;
	d->w7 = 0;
	wmb();

	pp_w(eth, PP_DMA_TX1_KICK, 1);
	eth->tx1_inflight++;
	ndev->stats.tx_packets++;
	ndev->stats.tx_bytes += len;
	spin_unlock_irqrestore(&eth->tx_lock, flags);

	dev_kfree_skb_any(skb);
	return NETDEV_TX_OK;
}

static void zx_pp_write_mac(struct zx_eth *eth, const u8 *mac)
{
	u32 lo = ((u32)mac[2] << 24) |
		 ((u32)mac[3] << 16) |
		 ((u32)mac[4] << 8)  |
		 mac[5];
	u32 hi = ((u32)mac[0] << 8) | mac[1];

	pp_w(eth, 0x04, lo);
	pp_w(eth, 0x08, (pp_r(eth, 0x08) & ~0xffffU) | hi);
	sw_w(eth, 0x00140, lo);
	sw_w(eth, 0x00144, (sw_r(eth, 0x00144) & ~0xffffU) | hi);
}

static int zx_port_set_mac_address(struct net_device *ndev, void *p)
{
	struct zx_port *zp = netdev_priv(ndev);
	int ret;

	ret = eth_mac_addr(ndev, p);
	if (ret)
		return ret;

	if (zp->port == 0)
		zx_pp_write_mac(zp->eth, ndev->dev_addr);
	return 0;
}

static int zx_port_open(struct net_device *ndev)
{
	struct zx_port *zp = netdev_priv(ndev);
	struct zx_eth *eth = zp->eth;

	netif_carrier_off(ndev);
	zp->speed = SPEED_UNKNOWN;
	zp->duplex = DUPLEX_UNKNOWN;

	mutex_lock(&eth->open_lock);
	if (eth->open_cnt++ == 0) {
		napi_enable(&eth->napi);
		pp_w(eth, PP_INT_MASK, pp_r(eth, PP_INT_MASK) & ~0x3U);
	}
	mutex_unlock(&eth->open_lock);

	netif_start_queue(ndev);
	mod_delayed_work(system_wq, &eth->phy_work, 0);
	return 0;
}

static int zx_port_stop(struct net_device *ndev)
{
	struct zx_port *zp = netdev_priv(ndev);
	struct zx_eth *eth = zp->eth;
	bool last_closed;

	netif_stop_queue(ndev);
	netif_carrier_off(ndev);
	zx279131_pp_offload_flush_dev(eth, ndev);
	zp->speed = SPEED_UNKNOWN;
	zp->duplex = DUPLEX_UNKNOWN;
	eth->phy_state[zp->port] = -1;
	sw_w(eth, SW_SMAC_PORT(zp->port),
	     sw_r(eth, SW_SMAC_PORT(zp->port)) & ~0x3);

	mutex_lock(&eth->open_lock);
	last_closed = (--eth->open_cnt == 0);
	if (last_closed) {
		pp_w(eth, PP_INT_MASK, pp_r(eth, PP_INT_MASK) | 0x7U);
		napi_disable(&eth->napi);
	}
	mutex_unlock(&eth->open_lock);

	if (last_closed) {
		cancel_delayed_work_sync(&eth->phy_work);
		hrtimer_cancel(&eth->tx_timer);
	}
	return 0;
}

static int zx_ethtool_get_link_ksettings(struct net_device *ndev,
					 struct ethtool_link_ksettings *cmd)
{
	struct zx_port *zp = netdev_priv(ndev);

	ethtool_link_ksettings_zero_link_mode(cmd, supported);
	ethtool_link_ksettings_add_link_mode(cmd, supported, 10baseT_Half);
	ethtool_link_ksettings_add_link_mode(cmd, supported, 10baseT_Full);
	ethtool_link_ksettings_add_link_mode(cmd, supported, 100baseT_Half);
	ethtool_link_ksettings_add_link_mode(cmd, supported, 100baseT_Full);
	ethtool_link_ksettings_add_link_mode(cmd, supported, 1000baseT_Full);
	ethtool_link_ksettings_add_link_mode(cmd, supported, Autoneg);
	ethtool_link_ksettings_add_link_mode(cmd, supported, TP);

	linkmode_copy(cmd->link_modes.advertising, cmd->link_modes.supported);

	cmd->base.port = PORT_TP;
	cmd->base.autoneg = AUTONEG_ENABLE;
	cmd->base.phy_address = zp->eth->phy_addr[zp->port];

	if (netif_carrier_ok(ndev)) {
		cmd->base.speed = zp->speed;
		cmd->base.duplex = zp->duplex;
	} else {
		cmd->base.speed = SPEED_UNKNOWN;
		cmd->base.duplex = DUPLEX_UNKNOWN;
	}

	return 0;
}

static const struct ethtool_ops zx_eth_ethtool_ops = {
	.get_link = ethtool_op_get_link,
	.get_link_ksettings = zx_ethtool_get_link_ksettings,
};

static const struct net_device_ops zx_port_netdev_ops = {
	.ndo_open = zx_port_open,
	.ndo_stop = zx_port_stop,
	.ndo_start_xmit = zx_port_xmit,
	.ndo_set_mac_address = zx_port_set_mac_address,
	.ndo_validate_addr = eth_validate_addr,
	.ndo_setup_tc = zx279131_pp_setup_tc,
};

static void zx_idm_rx_arm_desc(struct zx_eth *eth, u32 i, struct page *page,
			       dma_addr_t pa)
{
	struct zx_idm_rx_desc *d = &eth->idm_rx_ring[i];

	eth->idm_rx_page[i] = page;
	eth->idm_rx_dma[i] = pa;
	d->len = 0;
	d->ssid = 0;
	d->idm = 0;
	dma_wmb();
	d->buf_pa = cpu_to_le32(lower_32_bits(pa));
}

static struct page *zx_idm_alloc_rx_buf(struct zx_eth *eth, dma_addr_t *pa_out)
{
	struct page *page;
	dma_addr_t pa;

	page = page_pool_dev_alloc_pages(eth->idm_pool);
	if (!page)
		return NULL;

	pa = page_pool_get_dma_addr(page) + ZX_IDM_HEADROOM;
	if (unlikely(upper_32_bits(pa))) {
		page_pool_put_full_page(eth->idm_pool, page, false);
		return NULL;
	}

	if (unlikely(!idm_rx_coherent))
		dma_sync_single_for_device(eth->dev, pa, ZX_IDM_BUF_SIZE,
					   DMA_FROM_DEVICE);

	*pa_out = pa;
	return page;
}

static void zx_idm_tx_reclaim_locked(struct zx_eth *eth)
{
	u32 done;

	while (eth->idm_tx_inflight &&
	       (done = sw_r(eth, IDM_TX_DONE) & 0xffffU) > 0) {
		u32 budget = min3(done, eth->idm_tx_inflight, 256U);
		u32 n = 0;

		while (n < budget) {
			u32 i = eth->idm_tx_cons & (ZX_IDM_TX_RING_DEPTH - 1);
			struct sk_buff *skb = eth->idm_tx_skb[i];

			if (!skb)
				break;
			if (eth->idm_tx_mapped[i]) {
				dma_unmap_single(eth->dev, eth->idm_tx_dma[i],
						 eth->idm_tx_len[i],
						 DMA_TO_DEVICE);
				eth->idm_tx_mapped[i] = 0;
			}
			eth->idm_tx_skb[i] = NULL;
			dev_consume_skb_any(skb);
			eth->idm_tx_cons++;
			eth->idm_tx_inflight--;
			n++;
		}
		if (!n)
			break;
		wmb();
		sw_w(eth, IDM_TX_DOORBELL, n);
	}
}

static enum hrtimer_restart zx_idm_tx_timer_fn(struct hrtimer *t)
{
	struct zx_eth *eth = container_of(t, struct zx_eth, idm_tx_timer);
	unsigned long flags;
	bool keep;

	spin_lock_irqsave(&eth->idm_tx_lock, flags);
	zx_idm_tx_reclaim_locked(eth);
	keep = eth->idm_tx_inflight > 0 && eth->idm_ready;
	spin_unlock_irqrestore(&eth->idm_tx_lock, flags);

	if (keep) {
		hrtimer_forward_now(t, ns_to_ktime(ZX_IDM_TX_TIMER_NS));
		return HRTIMER_RESTART;
	}
	return HRTIMER_NORESTART;
}

static int zx_idm_poll(struct napi_struct *napi, int budget)
{
	struct zx_eth *eth = container_of(napi, struct zx_eth, idm_napi);
	unsigned long flags;
	int done = 0;

	if (READ_ONCE(eth->idm_tx_inflight)) {
		spin_lock_irqsave(&eth->idm_tx_lock, flags);
		zx_idm_tx_reclaim_locked(eth);
		spin_unlock_irqrestore(&eth->idm_tx_lock, flags);
	}

	while (done < budget) {
		u32 avail = sw_r(eth, IDM_RX_READY) & 0xffffU;
		struct net_device *last_wifi_dev = NULL;
		struct sk_buff_head tx_list;
		struct sk_buff *skb;
		u64 batch_pkts = 0, batch_bytes = 0;
		u64 batch_drops = 0, batch_unmapped = 0;
		u32 batch, n;
		int last_slot = -1;

		if (!avail)
			break;

		batch = min3(avail, (u32)(budget - done), 64U);
		__skb_queue_head_init(&tx_list);

		rcu_read_lock();
		for (n = 0; n < batch; n++) {
			struct zx_idm_rx_desc *d;
			struct page *page, *new_page;
			struct net_device *wifi_dev;
			dma_addr_t old_pa, new_pa;
			u32 i, len;
			u8 ssid_raw, chan, slot;

			if (n + 1 < batch) {
				u32 next_i = (eth->idm_rx_cons + 1) &
					     (ZX_IDM_RX_RING_DEPTH - 1);
				struct page *next_page = eth->idm_rx_page[next_i];

				prefetch(&eth->idm_rx_ring[next_i]);
				if (likely(next_page))
					prefetch((u8 *)page_address(next_page) +
						 ZX_IDM_HEADROOM);
			}

			i = eth->idm_rx_cons & (ZX_IDM_RX_RING_DEPTH - 1);
			d = &eth->idm_rx_ring[i];
			dma_rmb();

			len = le16_to_cpu(d->len) & 0x7ffU;
			ssid_raw = d->ssid;
			chan = (d->idm >> 7) & 1U;
			page = eth->idm_rx_page[i];
			old_pa = eth->idm_rx_dma[i];

			new_page = zx_idm_alloc_rx_buf(eth, &new_pa);
			if (!new_page) {
				/* Re-arm existing buffer in-place so the RX ring never stalls. */
				if (page) {
					if (unlikely(!idm_rx_coherent))
						dma_sync_single_for_device(eth->dev,
									   old_pa,
									   ZX_IDM_BUF_SIZE,
									   DMA_FROM_DEVICE);
					zx_idm_rx_arm_desc(eth, i, page, old_pa);
				}
				batch_drops++;
				eth->idm_rx_cons++;
				continue;
			}

			zx_idm_rx_arm_desc(eth, i, new_page, new_pa);

			if (!page || len < ETH_HLEN || len > ZX_IDM_BUF_SIZE ||
			    !(ssid_raw & BIT(3))) {
				if (page)
					page_pool_recycle_direct(eth->idm_pool,
								 page);
				batch_drops++;
				eth->idm_rx_cons++;
				continue;
			}

			slot = (chan << 3) | (ssid_raw & 0x7U);

			if (slot != last_slot) {
				wifi_dev = rcu_dereference(eth->idm_wifi_devs[slot]);
				if (unlikely(!wifi_dev || !netif_running(wifi_dev)))
					wifi_dev = NULL;
				last_slot = slot;
				last_wifi_dev = wifi_dev;
			} else {
				wifi_dev = last_wifi_dev;
			}

			if (unlikely(!wifi_dev)) {
				page_pool_recycle_direct(eth->idm_pool, page);
				batch_unmapped++;
				eth->idm_rx_cons++;
				continue;
			}

			if (unlikely(!idm_rx_coherent))
				dma_sync_single_for_cpu(eth->dev, old_pa, len,
							DMA_FROM_DEVICE);
			skb = napi_build_skb(page_address(page), PAGE_SIZE);
			if (unlikely(!skb)) {
				page_pool_recycle_direct(eth->idm_pool, page);
				batch_drops++;
				eth->idm_rx_cons++;
				continue;
			}

			skb_mark_for_recycle(skb);
			skb_reserve(skb, ZX_IDM_HEADROOM);
			skb_put(skb, len);
			skb->dev = wifi_dev;
			skb_reset_mac_header(skb);
			skb_set_network_header(skb, ETH_HLEN);
			skb->protocol = eth_hdr(skb)->h_proto;
			skb->ip_summed = CHECKSUM_UNNECESSARY;

			__skb_queue_tail(&tx_list, skb);
			batch_pkts++;
			batch_bytes += len;
			eth->idm_rx_cons++;
		}

		/*
		 * Commit consumed/re-armed RX count to IDM_RX_DOORBELL before
		 * bursting packets into Wi-Fi TX so SQMG never stalls on ring space.
		 */
		wmb();
		sw_w(eth, IDM_RX_DOORBELL, batch | (batch << 16));

		while ((skb = __skb_dequeue(&tx_list)) != NULL)
			dev_queue_xmit(skb);
		rcu_read_unlock();

		if (batch_pkts) {
			atomic64_add(batch_pkts, &eth->idm_rx_pkts);
			atomic64_add(batch_bytes, &eth->idm_rx_bytes);
		}
		if (batch_drops)
			atomic64_add(batch_drops, &eth->idm_rx_drops);
		if (batch_unmapped)
			atomic64_add(batch_unmapped, &eth->idm_rx_unmapped);

		done += (int)batch;
	}

	if (done < budget && napi_complete_done(napi, done)) {
		unsigned long irq_flags;

		local_irq_save(irq_flags);
		sw_w(eth, IDM_INT_MASK, sw_r(eth, IDM_INT_MASK) & ~IDM_INT_RX);
		local_irq_restore(irq_flags);
	}

	return done;
}

static irqreturn_t zx_idm_irq(int irq, void *dev_id)
{
	struct zx_eth *eth = dev_id;
	u32 st = sw_r(eth, IDM_INT_STAT) & 0xffffU;
	u32 mask = sw_r(eth, IDM_INT_MASK);

	if (!(st & IDM_INT_RX & ~mask))
		return IRQ_NONE;

	sw_w(eth, IDM_INT_MASK, mask | IDM_INT_RX | IDM_INT_TX);
	napi_schedule(&eth->idm_napi);
	return IRQ_HANDLED;
}

static int zx_idm_init(struct platform_device *pdev, struct zx_eth *eth)
{
	u32 v;
	int i, ret;

	eth->idm_irq = platform_get_irq_optional(pdev, 1);
	if (eth->idm_irq <= 0) {
		dev_info(eth->dev, "IDM IRQ missing in DT, Wi-Fi offload via IDM disabled\n");
		return 0;
	}

	spin_lock_init(&eth->idm_tx_lock);
	hrtimer_setup(&eth->idm_tx_timer, zx_idm_tx_timer_fn,
		      CLOCK_MONOTONIC, HRTIMER_MODE_REL);

	eth->idm_rx_ring = dmam_alloc_coherent(eth->dev,
					       ZX_IDM_RX_RING_DEPTH *
					       sizeof(*eth->idm_rx_ring),
					       &eth->idm_rx_pa, GFP_KERNEL);
	eth->idm_tx_ring = dmam_alloc_coherent(eth->dev,
					       ZX_IDM_TX_RING_DEPTH *
					       sizeof(*eth->idm_tx_ring),
					       &eth->idm_tx_pa, GFP_KERNEL);
	if (!eth->idm_rx_ring || !eth->idm_tx_ring)
		return -ENOMEM;

	if (upper_32_bits(eth->idm_rx_pa) || upper_32_bits(eth->idm_tx_pa) ||
	    ((eth->idm_rx_pa | eth->idm_tx_pa) & 0x3fU)) {
		dev_err(eth->dev, "IDM ring alignment/32-bit check failed\n");
		return -EINVAL;
	}

	eth->idm_rx_page = devm_kcalloc(eth->dev, ZX_IDM_RX_RING_DEPTH,
					sizeof(*eth->idm_rx_page), GFP_KERNEL);
	eth->idm_rx_dma = devm_kcalloc(eth->dev, ZX_IDM_RX_RING_DEPTH,
				       sizeof(*eth->idm_rx_dma), GFP_KERNEL);
	eth->idm_tx_skb = devm_kcalloc(eth->dev, ZX_IDM_TX_RING_DEPTH,
				       sizeof(*eth->idm_tx_skb), GFP_KERNEL);
	eth->idm_tx_dma = devm_kcalloc(eth->dev, ZX_IDM_TX_RING_DEPTH,
				       sizeof(*eth->idm_tx_dma), GFP_KERNEL);
	eth->idm_tx_len = devm_kcalloc(eth->dev, ZX_IDM_TX_RING_DEPTH,
				       sizeof(*eth->idm_tx_len), GFP_KERNEL);
	eth->idm_tx_mapped = devm_kcalloc(eth->dev, ZX_IDM_TX_RING_DEPTH,
					  sizeof(*eth->idm_tx_mapped),
					  GFP_KERNEL);
	if (!eth->idm_rx_page || !eth->idm_rx_dma ||
	    !eth->idm_tx_skb || !eth->idm_tx_dma ||
	    !eth->idm_tx_len || !eth->idm_tx_mapped)
		return -ENOMEM;

	eth->idm_napi_dev = alloc_netdev_dummy(0);
	if (!eth->idm_napi_dev)
		return -ENOMEM;
	netif_napi_add_weight(eth->idm_napi_dev, &eth->idm_napi,
			      zx_idm_poll, 256);

	{
		struct page_pool_params pp_params = {
			.order = 0,
			.flags = PP_FLAG_DMA_MAP,
			.pool_size = ZX_IDM_RX_RING_DEPTH * 2,
			.nid = NUMA_NO_NODE,
			.dev = eth->dev,
			.napi = &eth->idm_napi,
			.dma_dir = DMA_FROM_DEVICE,
			.max_len = ZX_IDM_BUF_SIZE,
			.offset = ZX_IDM_HEADROOM,
		};

		eth->idm_pool = page_pool_create(&pp_params);
		if (IS_ERR(eth->idm_pool)) {
			ret = PTR_ERR(eth->idm_pool);
			eth->idm_pool = NULL;
			goto err_napi;
		}
	}

	sw_w(eth, IDM_INT_MASK, 0xffU);
	sw_w(eth, IDM_CFG18, 0x80U);
	sw_w(eth, IDM_TIMEOUT, 20000U);
	sw_w(eth, IDM_CFG10, 0x20U);

	v = sw_r(eth, IDM_CTRL);
	sw_w(eth, IDM_CTRL, (v & 0xfff0ffffU) | 0x000f0000U);
	v = sw_r(eth, IDM_CTRL);
	sw_w(eth, IDM_CTRL, (v & 0xf00fffffU) | 0x02000000U);

	memset(eth->idm_rx_ring, 0,
	       ZX_IDM_RX_RING_DEPTH * sizeof(*eth->idm_rx_ring));
	memset(eth->idm_tx_ring, 0,
	       ZX_IDM_TX_RING_DEPTH * sizeof(*eth->idm_tx_ring));

	sw_w(eth, IDM_RX_BASE, lower_32_bits(eth->idm_rx_pa));
	sw_w(eth, IDM_TX_BASE, lower_32_bits(eth->idm_tx_pa));

	for (i = 0; i < ZX_IDM_RX_RING_DEPTH; i++) {
		struct page *page;
		dma_addr_t pa;

		page = zx_idm_alloc_rx_buf(eth, &pa);
		if (!page) {
			ret = -ENOMEM;
			goto err_unmap_rx;
		}
		zx_idm_rx_arm_desc(eth, i, page, pa);
		wmb();
		sw_w(eth, IDM_RX_DOORBELL, 1U << 16);
	}

	wmb();
	sw_w(eth, IDM_RING_NUM,
	     ((u32)ZX_IDM_TX_RING_DEPTH << 16) | ZX_IDM_RX_RING_DEPTH);

	napi_enable(&eth->idm_napi);
	ret = request_irq(eth->idm_irq, zx_idm_irq, 0, "zx279131-idm", eth);
	if (ret) {
		napi_disable(&eth->idm_napi);
		goto err_unmap_rx;
	}

	irq_set_affinity_and_hint(eth->idm_irq, cpumask_of(0));
	eth->idm_ready = true;
	sw_w(eth, IDM_INT_MASK, sw_r(eth, IDM_INT_MASK) & ~IDM_INT_RX);
	dev_info(eth->dev, "ZX279131 IDM initialized (irq=%d rx=%u tx=%u)\n",
		 eth->idm_irq, ZX_IDM_RX_RING_DEPTH, ZX_IDM_TX_RING_DEPTH);
	return 0;

err_unmap_rx:
	while (--i >= 0) {
		if (eth->idm_rx_page[i]) {
			page_pool_put_full_page(eth->idm_pool,
						eth->idm_rx_page[i], false);
			eth->idm_rx_page[i] = NULL;
		}
	}
	page_pool_destroy(eth->idm_pool);
	eth->idm_pool = NULL;
err_napi:
	netif_napi_del(&eth->idm_napi);
	free_netdev(eth->idm_napi_dev);
	eth->idm_napi_dev = NULL;
	return ret;
}

static void zx_idm_exit(struct zx_eth *eth)
{
	int i;

	if (!eth->idm_ready)
		return;

	eth->idm_ready = false;
	sw_w(eth, IDM_INT_MASK, 0xffU);
	hrtimer_cancel(&eth->idm_tx_timer);
	napi_disable(&eth->idm_napi);
	irq_set_affinity_and_hint(eth->idm_irq, NULL);
	free_irq(eth->idm_irq, eth);
	netif_napi_del(&eth->idm_napi);

	for (i = 0; i < ZX_IDM_RX_RING_DEPTH; i++) {
		if (!eth->idm_rx_page[i])
			continue;
		page_pool_put_full_page(eth->idm_pool, eth->idm_rx_page[i],
					false);
		eth->idm_rx_page[i] = NULL;
	}

	if (eth->idm_pool) {
		page_pool_destroy(eth->idm_pool);
		eth->idm_pool = NULL;
	}

	for (i = 0; i < ZX_IDM_TX_RING_DEPTH; i++) {
		if (!eth->idm_tx_skb[i])
			continue;
		if (eth->idm_tx_mapped[i]) {
			dma_unmap_single(eth->dev, eth->idm_tx_dma[i],
					 eth->idm_tx_len[i], DMA_TO_DEVICE);
			eth->idm_tx_mapped[i] = 0;
		}
		dev_kfree_skb_any(eth->idm_tx_skb[i]);
		eth->idm_tx_skb[i] = NULL;
	}

	free_netdev(eth->idm_napi_dev);
	eth->idm_napi_dev = NULL;
}

int zx279131_idm_xmit(struct zx_eth *eth, struct sk_buff *skb, u8 chan, u8 ssid)
{
	unsigned long flags;
	dma_addr_t pa;
	u16 map_len;
	u32 i, info;
	u8 mapped = 0;

	if (!eth || !eth->idm_ready || !skb || chan > 1 || ssid > 7) {
		if (skb)
			dev_kfree_skb_any(skb);
		return -EINVAL;
	}

	if (skb_put_padto(skb, ZX_IDM_TX_MIN_LEN) != 0) {
		atomic64_inc(&eth->idm_tx_drops);
		return -ENOMEM;
	}

	map_len = skb->len;
	if (unlikely(idm_tx_coherent)) {
		pa = virt_to_phys(skb->data);
		if (unlikely(upper_32_bits(pa))) {
			pa = dma_map_single(eth->dev, skb->data, map_len,
					    DMA_TO_DEVICE);
			mapped = 1;
		}
	} else {
		pa = dma_map_single(eth->dev, skb->data, map_len,
				    DMA_TO_DEVICE);
		mapped = 1;
	}
	if (mapped && dma_mapping_error(eth->dev, pa)) {
		atomic64_inc(&eth->idm_tx_drops);
		dev_kfree_skb_any(skb);
		return -ENOMEM;
	}

	spin_lock_irqsave(&eth->idm_tx_lock, flags);
	if (eth->idm_tx_inflight >= 64U)
		zx_idm_tx_reclaim_locked(eth);

	if (eth->idm_tx_inflight >= ZX_IDM_TX_RING_DEPTH - 1) {
		spin_unlock_irqrestore(&eth->idm_tx_lock, flags);
		if (mapped)
			dma_unmap_single(eth->dev, pa, map_len, DMA_TO_DEVICE);
		atomic64_inc(&eth->idm_tx_drops);
		dev_kfree_skb_any(skb);
		return -ENOSPC;
	}

	i = eth->idm_tx_prod & (ZX_IDM_TX_RING_DEPTH - 1);
	info = (u32)map_len | (((u32)ssid & 0x7U) << 28) | ((u32)chan << 31);
	eth->idm_tx_ring[i].buf_pa = cpu_to_le32(lower_32_bits(pa));
	eth->idm_tx_ring[i].info = cpu_to_le32(info);
	eth->idm_tx_skb[i] = skb;
	eth->idm_tx_dma[i] = pa;
	eth->idm_tx_len[i] = map_len;
	eth->idm_tx_mapped[i] = mapped;
	eth->idm_tx_prod++;
	eth->idm_tx_inflight++;

	wmb();
	sw_w(eth, IDM_TX_DOORBELL, 1U << 16);

	if (!hrtimer_active(&eth->idm_tx_timer))
		hrtimer_start(&eth->idm_tx_timer,
			      ns_to_ktime(ZX_IDM_TX_TIMER_NS),
			      HRTIMER_MODE_REL);

	spin_unlock_irqrestore(&eth->idm_tx_lock, flags);

	atomic64_inc(&eth->idm_tx_pkts);
	atomic64_add(map_len, &eth->idm_tx_bytes);
	return 0;
}

void zx279131_idm_set_wifi_dev(struct zx_eth *eth, u8 slot,
			       struct net_device *dev)
{
	if (!eth || slot >= ZX_IDM_WIFI_SLOTS)
		return;
	rcu_assign_pointer(eth->idm_wifi_devs[slot], dev);
}

static int zx_eth_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *mem_np;
	struct resource rmem;
	struct zx_eth *eth;
	struct resource *res;
	u8 base_mac[ETH_ALEN] = { 0x00, 0x41, 0x71, 0x00, 0x00, 0x50 };
	int ret, i;

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;

	eth = devm_kzalloc(dev, sizeof(*eth), GFP_KERNEL);
	if (!eth)
		return -ENOMEM;

	eth->dev = dev;
	spin_lock_init(&eth->tx_lock);
	spin_lock_init(&eth->bmu_lock);
	mutex_init(&eth->mdio_lock);
	mutex_init(&eth->open_lock);
	INIT_DELAYED_WORK(&eth->phy_work, zx_phy_poll_work);
	hrtimer_setup(&eth->tx_timer, zx_tx_timer_fn,
		      CLOCK_MONOTONIC, HRTIMER_MODE_REL);

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "pp");
	eth->pp = devm_ioremap_resource(dev, res);
	if (IS_ERR(eth->pp))
		return PTR_ERR(eth->pp);

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "sw");
	eth->sw = devm_ioremap_resource(dev, res);
	if (IS_ERR(eth->sw))
		return PTR_ERR(eth->sw);

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "mdio");
	eth->mdio = devm_ioremap_resource(dev, res);
	if (IS_ERR(eth->mdio))
		return PTR_ERR(eth->mdio);

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "topcrm");
	if (res)
		eth->topcrm = devm_ioremap(dev, res->start, resource_size(res));

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "efuse");
	if (res)
		eth->efuse = devm_ioremap(dev, res->start, resource_size(res));

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "pon");
	if (res)
		eth->pon = devm_ioremap(dev, res->start, resource_size(res));

	eth->mdio_wclk = devm_clk_get_optional_enabled(dev, "mdio_wclk");
	if (IS_ERR(eth->mdio_wclk))
		return PTR_ERR(eth->mdio_wclk);
	eth->mdio_pclk = devm_clk_get_optional_enabled(dev, "mdio_pclk");
	if (IS_ERR(eth->mdio_pclk))
		return PTR_ERR(eth->mdio_pclk);

	/* Region 0: cacheable data pool */
	mem_np = of_parse_phandle(dev->of_node, "memory-region", 0);
	if (!mem_np)
		return dev_err_probe(dev, -ENODEV, "missing memory-region[0]\n");
	ret = of_address_to_resource(mem_np, 0, &rmem);
	of_node_put(mem_np);
	if (ret)
		return ret;
	eth->pool0_pa = rmem.start;
	eth->pool_size = resource_size(&rmem);
	if (eth->pool_size < (size_t)(ZX_BP_NORMAL_NUM + ZX_BP_JUMBO_NUM) * ZX_BP_STRIDE)
		return -ENOMEM;
	eth->pool0_va = phys_to_virt(eth->pool0_pa);

	/* Region 1: non-cacheable descriptors & BP FIFO tables */
	mem_np = of_parse_phandle(dev->of_node, "memory-region", 1);
	if (!mem_np)
		return dev_err_probe(dev, -ENODEV, "missing memory-region[1]\n");
	ret = of_address_to_resource(mem_np, 0, &rmem);
	of_node_put(mem_np);
	if (ret)
		return ret;
	eth->rings_pa = rmem.start;
	eth->rings_size = resource_size(&rmem);
	if (eth->rings_size < 0x00240000)
		return -ENOMEM;
	eth->rings_va = devm_memremap(dev, eth->rings_pa, eth->rings_size, MEMREMAP_WC);
	if (IS_ERR(eth->rings_va))
		return PTR_ERR(eth->rings_va);

	/*
	 * PP_RX_RING_PA (0x00f0, ppglb_set_desc_baseaddr) covers 2 MB:
	 *   +0x000000..+0x0fffff (1 MB): 16 CPU RX descriptor rings (16*4096*16B)
	 *   +0x100000..+0x1fffff (1 MB): PP QMG external DDR queue-descriptor overflow
	 * Place TX rings and BP FIFO tables at +0x200000+ (matches stock layout).
	 */
	eth->rx_rings_pa = eth->rings_pa;
	eth->rx_rings_va = eth->rings_va;
	eth->tx0_pa      = eth->rings_pa + 0x00200000;
	eth->tx0_va      = (struct zx_pp_tx_desc *)((u8 *)eth->rings_va + 0x00200000);
	eth->tx1_pa      = eth->rings_pa + 0x00210000;
	eth->tx1_va      = (struct zx_pp_tx_desc *)((u8 *)eth->rings_va + 0x00210000);
	eth->bp_tbl0_pa  = eth->rings_pa + 0x00220000;
	eth->bp_tbl0_va  = (__be16 *)((u8 *)eth->rings_va + 0x00220000);
	eth->bp_tbl1_pa  = eth->rings_pa + 0x00230000;
	eth->bp_tbl1_va  = (__be16 *)((u8 *)eth->rings_va + 0x00230000);

	eth->irq = platform_get_irq(pdev, 0);
	if (eth->irq < 0)
		return eth->irq;

	eth->mii = devm_mdiobus_alloc(dev);
	if (!eth->mii)
		return -ENOMEM;
	eth->mii->name = "zx279131-mdio";
	snprintf(eth->mii->id, MII_BUS_ID_SIZE, "zx279131-mdio");
	eth->mii->parent = dev;
	eth->mii->read = zx_mdio_read;
	eth->mii->write = zx_mdio_write;
	eth->mii->priv = eth;

	ret = devm_mdiobus_register(dev, eth->mii);
	if (ret)
		return dev_err_probe(dev, ret, "mdiobus_register failed\n");

	for (i = 0; i < ZX_NR_PORTS; i++)
		eth->phy_addr[i] = 10 + i;

	zx_hw_reset_and_clks(eth);
	zx_pp_init(eth);
	zx_switch_init(eth);

	ret = zx_idm_init(pdev, eth);
	if (ret)
		return dev_err_probe(dev, ret, "idm_init failed\n");

	eth->napi_dev = alloc_netdev_dummy(0);
	if (!eth->napi_dev) {
		zx_idm_exit(eth);
		return -ENOMEM;
	}
	netif_napi_add(eth->napi_dev, &eth->napi, zx_eth_poll);

	ret = devm_request_irq(dev, eth->irq, zx_eth_irq, 0, "zx279131-pp", eth);
	if (ret) {
		netif_napi_del(&eth->napi);
		free_netdev(eth->napi_dev);
		zx_idm_exit(eth);
		return dev_err_probe(dev, ret, "request_irq failed\n");
	}
	irq_set_affinity_and_hint(eth->irq, cpumask_of(0));

	of_get_mac_address(dev->of_node, base_mac);
	zx_pp_write_mac(eth, base_mac);

	ret = zx279131_pp_offload_init(eth);
	if (ret) {
		irq_set_affinity_and_hint(eth->irq, NULL);
		netif_napi_del(&eth->napi);
		free_netdev(eth->napi_dev);
		zx_idm_exit(eth);
		return dev_err_probe(dev, ret, "pp_offload_init failed\n");
	}

	platform_set_drvdata(pdev, eth);

	for (i = 0; i < ZX_NR_PORTS; i++) {
		struct net_device *ndev;
		struct zx_port *zp;
		u8 mac[ETH_ALEN];

		ndev = alloc_etherdev(sizeof(*zp));
		if (!ndev) {
			ret = -ENOMEM;
			goto err_unreg;
		}
		SET_NETDEV_DEV(ndev, dev);
		snprintf(ndev->name, IFNAMSIZ, "lan%d", i + 1);

		zp = netdev_priv(ndev);
		zp->eth = eth;
		zp->ndev = ndev;
		zp->port = i;
		zp->speed = SPEED_UNKNOWN;
		zp->duplex = DUPLEX_UNKNOWN;

		memcpy(mac, base_mac, ETH_ALEN);
		mac[5] += i;
		eth_hw_addr_set(ndev, mac);

		ndev->netdev_ops = &zx_port_netdev_ops;
		ndev->ethtool_ops = &zx_eth_ethtool_ops;
		ndev->features |= NETIF_F_SG | NETIF_F_FRAGLIST | NETIF_F_HW_TC;
		ndev->hw_features |= NETIF_F_SG | NETIF_F_FRAGLIST | NETIF_F_HW_TC;
		netif_carrier_off(ndev);

		ret = register_netdev(ndev);
		if (ret) {
			free_netdev(ndev);
			goto err_unreg;
		}
		eth->ports[i] = zp;
	}

	mutex_lock(&zx_eth_pon_lock);
	zx_eth_singleton = eth;
	mutex_unlock(&zx_eth_pon_lock);

	dev_info(dev, "ZX279131 PP/SW Ethernet registered (lan1..lan4, pool=%pa, bmu_en=%u)\n",
		 &eth->pool0_pa, pp_r(eth, PP_BMU_EN));
	return 0;

err_unreg:
	while (--i >= 0) {
		if (eth->ports[i]) {
			unregister_netdev(eth->ports[i]->ndev);
			free_netdev(eth->ports[i]->ndev);
			eth->ports[i] = NULL;
		}
	}
	zx279131_pp_offload_exit(eth);
	irq_set_affinity_and_hint(eth->irq, NULL);
	zx_idm_exit(eth);
	netif_napi_del(&eth->napi);
	free_netdev(eth->napi_dev);
	return ret;
}

static void zx_eth_remove(struct platform_device *pdev)
{
	struct zx_eth *eth = platform_get_drvdata(pdev);
	int i;

	mutex_lock(&zx_eth_pon_lock);
	if (zx_eth_singleton == eth)
		zx_eth_singleton = NULL;
	mutex_unlock(&zx_eth_pon_lock);

	cancel_delayed_work_sync(&eth->phy_work);
	hrtimer_cancel(&eth->tx_timer);
	for (i = 0; i < ZX_NR_PORTS; i++) {
		if (eth->ports[i]) {
			unregister_netdev(eth->ports[i]->ndev);
			free_netdev(eth->ports[i]->ndev);
			eth->ports[i] = NULL;
		}
	}
	zx279131_pp_offload_exit(eth);
	irq_set_affinity_and_hint(eth->irq, NULL);
	zx_idm_exit(eth);
	netif_napi_del(&eth->napi);
	free_netdev(eth->napi_dev);
}

int zx279131_eth_pon_hw_prepare(void)
{
	struct zx_eth *eth;

	mutex_lock(&zx_eth_pon_lock);
	eth = zx_eth_singleton;
	if (!eth) {
		mutex_unlock(&zx_eth_pon_lock);
		return -ENODEV;
	}

	if (eth->topcrm)
		writel(readl(eth->topcrm + 0x4c) | 0x7e00U, eth->topcrm + 0x4c);
	udelay(100);

	if (eth->pon) {
		writel(0, eth->pon + 0x240004);
		udelay(200);
		writel(0xffffffffU, eth->pon + 0x240004);
		udelay(200);
	}

	mutex_unlock(&zx_eth_pon_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279131_eth_pon_hw_prepare);

int zx279131_eth_pon_register(const struct zx279131_pon_pp_ops *ops, void *priv)
{
	struct zx_eth *eth;

	if (!ops)
		return -EINVAL;

	mutex_lock(&zx_eth_pon_lock);
	eth = zx_eth_singleton;
	if (!eth) {
		mutex_unlock(&zx_eth_pon_lock);
		return -ENODEV;
	}

	WRITE_ONCE(eth->pon_priv, priv);
	rcu_assign_pointer(eth->pon_ops, ops);

	mutex_lock(&eth->open_lock);
	if (!eth->pon_rx_enabled) {
		eth->pon_rx_enabled = true;
		if (eth->open_cnt++ == 0) {
			napi_enable(&eth->napi);
			pp_w(eth, PP_INT_MASK, pp_r(eth, PP_INT_MASK) & ~0x3U);
		}
	}
	mutex_unlock(&eth->open_lock);
	mutex_unlock(&zx_eth_pon_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279131_eth_pon_register);

void zx279131_eth_pon_unregister(void *priv)
{
	struct zx_eth *eth;
	bool last_closed = false;

	mutex_lock(&zx_eth_pon_lock);
	eth = zx_eth_singleton;
	if (!eth || eth->pon_priv != priv) {
		mutex_unlock(&zx_eth_pon_lock);
		return;
	}

	RCU_INIT_POINTER(eth->pon_ops, NULL);
	synchronize_rcu();
	WRITE_ONCE(eth->pon_priv, NULL);

	mutex_lock(&eth->open_lock);
	if (eth->pon_rx_enabled) {
		eth->pon_rx_enabled = false;
		last_closed = (--eth->open_cnt == 0);
		if (last_closed) {
			pp_w(eth, PP_INT_MASK, pp_r(eth, PP_INT_MASK) | 0x7U);
			napi_disable(&eth->napi);
		}
	}
	mutex_unlock(&eth->open_lock);
	mutex_unlock(&zx_eth_pon_lock);

	if (last_closed) {
		cancel_delayed_work_sync(&eth->phy_work);
		hrtimer_cancel(&eth->tx_timer);
	}
}
EXPORT_SYMBOL_GPL(zx279131_eth_pon_unregister);

int zx279131_eth_pon_xmit_omci(const void *pdu, unsigned int len, u16 gem_id)
{
	struct zx_eth *eth = READ_ONCE(zx_eth_singleton);
	struct zx_pp_tx_desc *d;
	unsigned long flags;
	u8 *dst;
	int bp;

	if (!eth || !pdu || !len || len > 2000)
		return -EINVAL;

	spin_lock_irqsave(&eth->tx_lock, flags);
	zx_tx_reclaim_locked(eth);
	if (eth->tx0_inflight >= ZX_TX_STOP_THRESH) {
		spin_unlock_irqrestore(&eth->tx_lock, flags);
		return -EBUSY;
	}

	bp = zx_bmu_alloc_bp(eth, 0x180U);
	if (bp < 0 || bp >= ZX_BP_NORMAL_NUM) {
		spin_unlock_irqrestore(&eth->tx_lock, flags);
		return -ENOMEM;
	}

	dst = (u8 *)eth->pool0_va + bp * ZX_BP_STRIDE + ZX_PKT_HEADROOM;
	memcpy(dst, pdu, len);
	dma_sync_single_for_device(eth->dev,
				   eth->pool0_pa + (phys_addr_t)bp * ZX_BP_STRIDE,
				   ALIGN(ZX_PKT_HEADROOM + len, 64),
				   DMA_TO_DEVICE);

	d = &eth->tx0_va[eth->tx0_idx];
	eth->tx0_idx = (eth->tx0_idx + 1) & (ZX_TX_RING_DEPTH - 1);

	d->w0 = 0x8000;
	d->w1 = 7U << 22;
	d->w2 = ((u32)bp << 16) | gem_id;
	d->w3 = 0x20000023U |
		((ZX_PKT_HEADROOM & 0x3fU) << 9) |
		((len & 0x3fffU) << 15);
	d->w4 = 0;
	d->w5 = 0;
	d->w6 = 4;
	d->w7 = 0;
	wmb();

	pp_w(eth, PP_DMA_TX0_KICK, 1);
	eth->tx0_inflight++;
	spin_unlock_irqrestore(&eth->tx_lock, flags);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279131_eth_pon_xmit_omci);

int zx279131_eth_pon_xmit_data(struct sk_buff *skb, u8 tcont, u8 queue,
			       u16 gem_id, bool unicast, bool xmit_more)
{
	struct zx_eth *eth = READ_ONCE(zx_eth_singleton);
	struct zx_pp_tx_desc *d;
	unsigned long flags;
	u32 len, pad_len, da_type;
	u8 *dst;
	int bp;

	(void)xmit_more;

	if (!eth || !skb)
		return -EINVAL;
	if (skb->len > 2000)
		return -EMSGSIZE;

	spin_lock_irqsave(&eth->tx_lock, flags);
	if (eth->tx0_inflight >= ZX_TX_RECLAIM_THRESH)
		zx_tx_reclaim_locked(eth);
	if (eth->tx0_inflight >= ZX_TX_STOP_THRESH) {
		eth->tx0_stopped = true;
		zx_tx_set_pon_queue(eth, true);
		if (!hrtimer_active(&eth->tx_timer))
			hrtimer_start(&eth->tx_timer,
				      ns_to_ktime(ZX_TX_TIMER_NS),
				      HRTIMER_MODE_REL);
		spin_unlock_irqrestore(&eth->tx_lock, flags);
		return -EBUSY;
	}

	bp = zx_bmu_alloc_bp(eth, 0x200U);
	if (bp < 0 || bp >= ZX_BP_NORMAL_NUM) {
		spin_unlock_irqrestore(&eth->tx_lock, flags);
		return -ENOMEM;
	}

	len = skb->len;
	pad_len = max_t(u32, len, 64);
	dst = (u8 *)eth->pool0_va + bp * ZX_BP_STRIDE + ZX_PKT_HEADROOM;
	skb_copy_bits(skb, 0, dst, len);
	if (pad_len > len)
		memset(dst + len, 0, pad_len - len);

	dma_sync_single_for_device(eth->dev,
				   eth->pool0_pa + (phys_addr_t)bp * ZX_BP_STRIDE,
				   ALIGN(ZX_PKT_HEADROOM + pad_len, 64),
				   DMA_TO_DEVICE);

	d = &eth->tx0_va[eth->tx0_idx];
	eth->tx0_idx = (eth->tx0_idx + 1) & (ZX_TX_RING_DEPTH - 1);

	da_type = is_broadcast_ether_addr(dst) ? 1U :
		  (is_multicast_ether_addr(dst) ? 2U : 0U);
	d->w0 = 0x8000;
	d->w1 = (da_type << 30) |
		(((((u32)tcont << 3) | (queue & 0x7U)) & 0xffU) << 22);
	d->w2 = ((u32)bp << 16) | gem_id;
	d->w3 = 0x20000021U |
		((ZX_PKT_HEADROOM & 0x3fU) << 9) |
		((pad_len & 0x3fffU) << 15);
	d->w4 = 0;
	d->w5 = 0;
	d->w6 = 4;
	d->w7 = 0;
	wmb();

	pp_w(eth, PP_DMA_TX0_KICK, 1);
	eth->tx0_inflight++;
	spin_unlock_irqrestore(&eth->tx_lock, flags);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279131_eth_pon_xmit_data);

int zx279131_eth_pon_setup_tc(struct net_device *dev, enum tc_setup_type type,
			      void *type_data)
{
	return zx279131_pp_setup_tc(dev, type, type_data);
}
EXPORT_SYMBOL_GPL(zx279131_eth_pon_setup_tc);

void zx279131_eth_pon_offload_flush(void)
{
	struct zx_eth *eth = READ_ONCE(zx_eth_singleton);

	if (eth)
		zx279131_pp_offload_flush_all(eth);
}
EXPORT_SYMBOL_GPL(zx279131_eth_pon_offload_flush);

u32 zx279131_eth_pp_read(u32 off)
{
	struct zx_eth *eth = READ_ONCE(zx_eth_singleton);

	return eth ? pp_r(eth, off) : 0;
}
EXPORT_SYMBOL_GPL(zx279131_eth_pp_read);

void zx279131_eth_pp_write(u32 off, u32 val)
{
	struct zx_eth *eth = READ_ONCE(zx_eth_singleton);

	if (eth)
		pp_w(eth, off, val);
}
EXPORT_SYMBOL_GPL(zx279131_eth_pp_write);

u32 zx279131_eth_sw_read(u32 off)
{
	struct zx_eth *eth = READ_ONCE(zx_eth_singleton);

	return eth ? sw_r(eth, off) : 0;
}
EXPORT_SYMBOL_GPL(zx279131_eth_sw_read);

void zx279131_eth_sw_write(u32 off, u32 val)
{
	struct zx_eth *eth = READ_ONCE(zx_eth_singleton);

	if (eth)
		sw_w(eth, off, val);
}
EXPORT_SYMBOL_GPL(zx279131_eth_sw_write);

static const struct of_device_id zx_eth_of_match[] = {
	{ .compatible = "zte,zx279131-eth" },
	{ }
};
MODULE_DEVICE_TABLE(of, zx_eth_of_match);

static struct platform_driver zx_eth_driver = {
	.driver = {
		.name = "zx279131-eth",
		.of_match_table = zx_eth_of_match,
	},
	.probe = zx_eth_probe,
	.remove = zx_eth_remove,
};
module_platform_driver(zx_eth_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("ZTE ZX279131 PP/Switch/MDIO 4-port Ethernet driver");
