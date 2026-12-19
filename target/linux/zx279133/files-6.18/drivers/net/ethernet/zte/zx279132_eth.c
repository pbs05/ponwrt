// SPDX-License-Identifier: GPL-2.0-only
/*
 * ZTE ZX279132 Ethernet driver (NP/PPS/IDM + XMAC0/XPCS0/SerDes0 + SMAC1..3/GEPHY + MDIO0)
 */

#include <linux/bitmap.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/gfp.h>
#include <linux/gpio/consumer.h>
#include <linux/if_vlan.h>
#include <linux/interrupt.h>
#include <linux/iopoll.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_mdio.h>
#include <linux/of_net.h>
#include <linux/of_reserved_mem.h>
#include <linux/phy.h>
#include <linux/platform_device.h>
#include <linux/rcupdate.h>
#include <linux/slab.h>
#include <linux/u64_stats_sync.h>
#include <linux/unaligned.h>
#include <linux/zx279132_pon_np.h>
#include <net/page_pool/helpers.h>

#include "zx279132_eth.h"

static DEFINE_MUTEX(zx279132_eth_pon_lock);
static struct zx279132_eth *zx279132_eth_singleton;

static uint cpu_start_pc;
module_param(cpu_start_pc, uint, 0444);
MODULE_PARM_DESC(cpu_start_pc,
		 "PPU start PC for CPU port 15 (default 0: per-port unicast TX)");

static void zx_rmem_release(void *data)
{
	of_reserved_mem_device_release(data);
}

static inline u32 nppt_r(struct zx279132_eth *eth, u32 off)
{
	return readl(eth->nppt + off);
}

static inline void nppt_w(struct zx279132_eth *eth, u32 off, u32 val)
{
	writel(val, eth->nppt + off);
}

static inline u32 idm_r(struct zx279132_eth *eth, u32 off)
{
	return readl(eth->nppt + NPPT_IDM_BASE + off);
}

static inline void idm_w(struct zx279132_eth *eth, u32 off, u32 val)
{
	writel(val, eth->nppt + NPPT_IDM_BASE + off);
}

static inline void set_clr_bits(void __iomem *reg, u32 set, u32 clr)
{
	writel((readl(reg) & ~clr) | set, reg);
}

/* ---------- MDIO0 (Clause-22) ---------- */

static int zx279132_mdio_read(struct mii_bus *bus, int addr, int reg)
{
	struct zx279132_eth *eth = bus->priv;
	u32 stat, val;
	int ret;

	mutex_lock(&eth->mdio_lock);
	writel(0, eth->mdio + MDIO_CMD);
	writel(0, eth->mdio + MDIO_STAT);
	writel(0, eth->mdio + MDIO_ADDR);
	writel(0x5800U | ((addr & 0x1fU) << 5) | (reg & 0x1fU),
	       eth->mdio + MDIO_CMD);

	ret = readl_poll_timeout(eth->mdio + MDIO_STAT, stat, stat & 1U,
				 5, 20000);
	val = readl(eth->mdio + MDIO_RDATA) & 0xffffU;
	writel(0, eth->mdio + MDIO_STAT);
	writel(readl(eth->mdio + MDIO_CMD) & ~0x4000U, eth->mdio + MDIO_CMD);
	mutex_unlock(&eth->mdio_lock);

	return ret ? ret : (int)val;
}

static int zx279132_mdio_write(struct mii_bus *bus, int addr, int reg, u16 val)
{
	struct zx279132_eth *eth = bus->priv;
	u32 stat;
	int ret;

	mutex_lock(&eth->mdio_lock);
	writel(0, eth->mdio + MDIO_CMD);
	writel(0, eth->mdio + MDIO_STAT);
	writel(0, eth->mdio + MDIO_ADDR);
	writel(val, eth->mdio + MDIO_WDATA);
	writel(0x5400U | ((addr & 0x1fU) << 5) | (reg & 0x1fU),
	       eth->mdio + MDIO_CMD);

	ret = readl_poll_timeout(eth->mdio + MDIO_STAT, stat, stat & 1U,
				 5, 20000);
	writel(0, eth->mdio + MDIO_STAT);
	writel(readl(eth->mdio + MDIO_CMD) & ~0x4000U, eth->mdio + MDIO_CMD);
	mutex_unlock(&eth->mdio_lock);

	return ret;
}

static int zx279132_mdio_register(struct zx279132_eth *eth)
{
	struct device_node *mdio_np;
	struct mii_bus *bus;
	int ret;

	mdio_np = of_get_child_by_name(eth->dev->of_node, "mdio");
	if (!mdio_np) {
		dev_err(eth->dev, "missing mdio child node\n");
		return -ENODEV;
	}

	/* Hardware reset RTL8226B before scanning MDIO so its internal MCU boots cleanly */
	eth->phy_reset = devm_gpiod_get_optional(eth->dev, "phy-reset",
						 GPIOD_OUT_HIGH);
	if (IS_ERR(eth->phy_reset)) {
		ret = PTR_ERR(eth->phy_reset);
		of_node_put(mdio_np);
		return ret;
	}
	if (eth->phy_reset) {
		msleep(25);
		gpiod_set_value_cansleep(eth->phy_reset, 0);
		msleep(150);
	}

	bus = devm_mdiobus_alloc(eth->dev);
	if (!bus) {
		of_node_put(mdio_np);
		return -ENOMEM;
	}

	bus->name = "zx279132-mdio0";
	bus->read = zx279132_mdio_read;
	bus->write = zx279132_mdio_write;
	bus->priv = eth;
	bus->parent = eth->dev;
	snprintf(bus->id, MII_BUS_ID_SIZE, "%s-mdio0", dev_name(eth->dev));

	ret = of_mdiobus_register(bus, mdio_np);
	of_node_put(mdio_np);
	if (ret) {
		dev_err(eth->dev, "of_mdiobus_register failed: %d\n", ret);
		return ret;
	}

	eth->mii = bus;
	return 0;
}

/* ---------- TopCRM / GEPHY / NP / PPS / TM / QMG / PPU ---------- */

static int zx279132_tm_red_write(struct zx279132_eth *eth, u32 cmd,
				 u32 d1c, u32 d20, u32 d24, u32 d28)
{
	u32 stat;
	int ret;

	ret = readl_poll_timeout(eth->nppt + NPPT_TM_RED_STAT, stat,
				 stat & 1U, 1, 5000);
	if (ret)
		return ret;

	nppt_w(eth, NPPT_TM_RED_CMD, cmd);
	nppt_w(eth, NPPT_TM_RED_D3, d28);
	nppt_w(eth, NPPT_TM_RED_D2, d24);
	nppt_w(eth, NPPT_TM_RED_D1, d20);
	/* Writing D0 (+0x2001c) commits the TM/RED table entry */
	nppt_w(eth, NPPT_TM_RED_D0, d1c);
	return 0;
}

static u32 zx279133_red_in_q_cfg(u32 q)
{
	/* Table 2 in_buffer_queue_cfg D0: guart_space[13:0] | (max_space[13:0] << 14).
	 * Budgeted within ZX279133 BMU=0 on-chip SMCT SRAM (8159 256B cells;
	 * sum(guart) = 7900 when q 0x140 is enabled, every non-WOE queue >= 8 cells > 1518B MTU).
	 * WOE v2 queues (0x187..0x18c) MUST be 0 (matching vendor np.ko .rodata+0xf9c0)
	 * so WOE DDR traffic never allocates/leaks SMCT RAM-IN share space (0x200d8).
	 */
	if (q < 0x010U)
		return (0x1000U << 14) | 0x0060U;
	if (q < 0x040U && !(q & 0x7U))
		return (0x1000U << 14) | 0x0040U;
	if (q < 0x140U)
		return (0x0800U << 14) | 0x0008U;
	if (q >= 0x140U && q <= 0x160U && !(q & 0x7U))
		return (0x1400U << 14) | 0x0240U;
	if (q <= 0x167U)
		return (0x0400U << 14) | 0x0008U;
	if (q <= 0x180U)
		return (0x0400U << 14) | 0x000cU;
	if (q <= 0x186U)
		return (0x0200U << 14) | 0x0008U;
	if (q <= 0x18cU)
		return 0U;
	if (q == 0x190U)
		return (0x0800U << 14) | 0x0040U;
	return (0x0400U << 14) | 0x0008U;
}

static u32 zx279133_red_out_q_cfg(u32 q)
{
	/* BMU=0 on-chip SMCT mode: only WOE v2 (0x187..0x18c) has its own DDR
	 * buffer pool; PON/UNI/CPU queues must keep Table 0 = 0 so RED never
	 * requests non-existent BMU DDR pointers (0x20098 red bmu bp fail).
	 */
	if (q >= 0x187U && q <= 0x18cU)
		return 0x00e00020U; /* guart=0x020 | (max=0x0e00 << 12) */
	if (q >= 0x18dU && q <= 0x18fU)
		return 0x000007ffU;
	return 0U;
}

int zx279132_tm_red_set_drop(struct zx279132_eth *eth, u32 qid, bool drop_all)
{
	u32 cmd, d1c, d20 = 0, d24 = 0, d28 = 0;
	int ret;

	if (!eth || qid > 0x190U)
		return -EINVAL;

	if (eth->is_zx279133 && qid >= 0x187U && qid <= 0x18cU) {
		cmd = qid;
		d1c = drop_all ? 0U : zx279133_red_out_q_cfg(qid);
	} else {
		cmd = qid | 0x00800000U;
		if (drop_all) {
			d1c = 0x00000000U;
		} else if (eth->is_zx279133) {
			d1c = zx279133_red_in_q_cfg(qid);
			d20 = 0xf0000000U;
			d24 = 0xffffffffU;
			d28 = 0x000fffffU;
		} else {
			d1c = (qid >= 0x140U) ? 0x040000b0U : 0x04000020U;
		}
	}

	mutex_lock(&eth->red_lock);
	ret = zx279132_tm_red_write(eth, cmd, d1c, d20, d24, d28);
	mutex_unlock(&eth->red_lock);
	return ret;
}

static int zx279132_ssch_ind_write(struct zx279132_eth *eth, u32 table_id,
				   u32 idx, u32 val)
{
	u32 stat;
	int ret;

	ret = readl_poll_timeout(eth->nppt + NPPT_TM_SSCH_IND_STAT, stat,
				 stat & 1U, 1, 5000);
	if (ret)
		return ret;

	/* Vendor ssch_ind_write: write CMD (+0x2c014) first, poll, then WDATA (+0x2c01c) */
	nppt_w(eth, NPPT_TM_SSCH_IND_CMD,
	       ((table_id & 0x7U) << 22) | (idx & 0x3fffffU));
	ret = readl_poll_timeout(eth->nppt + NPPT_TM_SSCH_IND_STAT, stat,
				 stat & 1U, 1, 5000);
	if (ret)
		return ret;

	nppt_w(eth, NPPT_TM_SSCH_IND_DATA, val);
	return 0;
}

static void zx279133_chip201_update_shaper(struct zx279132_port *zp, int speed)
{
	struct zx279132_eth *eth;
	u64 eff_clk, rate_kbps;
	u32 ssch_port, fill, fill_max;

	if (!zp || !zp->eth || !zp->eth->is_zx279133 ||
	    !zp->eth->has_chip201 || !zp->miniolt_tpid ||
	    zp->np_port < 1U || zp->np_port > 8U)
		return;

	eth = zp->eth;
	ssch_port = zp->np_port - 1U;

	switch (speed) {
	case SPEED_10:
		rate_kbps = 9980ULL;
		break;
	case SPEED_100:
		rate_kbps = 99800ULL;
		break;
	case SPEED_1000:
		rate_kbps = 998000ULL;
		break;
	case SPEED_2500:
		rate_kbps = 2500000ULL;
		break;
	default:
		mutex_lock(&eth->red_lock);
		set_clr_bits(eth->nppt + NPPT_TM_SSCH_CTRL, 0,
			     BIT(2U + ssch_port));
		mutex_unlock(&eth->red_lock);
		return;
	}

	eff_clk = eth->tm_clk_rate ?
		  div_u64((u64)eth->tm_clk_rate * 343625ULL, 307250ULL) :
		  343625000ULL;
	fill = (u32)DIV_ROUND_CLOSEST_ULL(1025ULL * 32000ULL * rate_kbps,
					  eff_clk);
	fill_max = 10000U;

	mutex_lock(&eth->red_lock);
	if (!zx279132_ssch_ind_write(eth, 1U, ssch_port, fill) &&
	    !zx279132_ssch_ind_write(eth, 2U, ssch_port, fill_max))
		set_clr_bits(eth->nppt + NPPT_TM_SSCH_CTRL,
			     BIT(2U + ssch_port) | BIT(0), 0);
	mutex_unlock(&eth->red_lock);
}

static int zx279132_spa_write_port_attr(struct zx279132_eth *eth, u32 entry)
{
	u32 port = entry >> 21;
	u32 bit0 = (entry >> 20) & 1U;
	u32 mode4 = (entry >> 16) & 0xfU;
	u32 pc = entry & 0xffffU;
	u32 stat, val;
	int ret;

	nppt_w(eth, NPPT_SPA_CTRL, (port << 20) | 0x08000000U);
	ret = readl_poll_timeout(eth->nppt + NPPT_SPA_STAT, stat,
				 stat & 1U, 1, 5000);
	if (ret)
		return ret;

	val = (nppt_r(eth, NPPT_SPA_DATA) & 0xff000000U) |
	      bit0 | (pc << 1) | (mode4 << 15);
	if (port == 15U)
		val &= ~BIT(31);
	ret = readl_poll_timeout(eth->nppt + NPPT_SPA_STAT, stat,
				 stat & 1U, 1, 5000);
	if (ret)
		return ret;

	nppt_w(eth, NPPT_SPA_CTRL, port << 20);
	nppt_w(eth, NPPT_SPA_DATA, val);
	return readl_poll_timeout(eth->nppt + NPPT_SPA_STAT, stat,
				  stat & 1U, 1, 5000);
}

static int zx279132_spa_set_pkt_filter(struct zx279132_eth *eth, u32 port)
{
	u32 stat, val;
	int ret;

	nppt_w(eth, NPPT_SPA_CTRL, (port << 20) | 0x0800000aU);
	ret = readl_poll_timeout(eth->nppt + NPPT_SPA_STAT, stat,
				 stat & 1U, 1, 5000);
	if (ret)
		return ret;

	val = (nppt_r(eth, NPPT_SPA_DATA) & 0xf0000000U) | 0x0fffc00cU;
	ret = readl_poll_timeout(eth->nppt + NPPT_SPA_STAT, stat,
				 stat & 1U, 1, 5000);
	if (ret)
		return ret;

	nppt_w(eth, NPPT_SPA_CTRL, (port << 20) | 0x0aU);
	nppt_w(eth, NPPT_SPA_DATA, val);
	return 0;
}

static int zx279132_spa_set_port_cfg1(struct zx279132_eth *eth, u32 port)
{
	u32 stat, val;
	int ret;

	nppt_w(eth, NPPT_SPA_CTRL, (port << 20) | 0x08000001U);
	ret = readl_poll_timeout(eth->nppt + NPPT_SPA_STAT, stat,
				 stat & 1U, 1, 5000);
	if (ret)
		return ret;

	val = (nppt_r(eth, NPPT_SPA_DATA) & ~0x00000fffU) | 0x0000088fU;
	ret = readl_poll_timeout(eth->nppt + NPPT_SPA_STAT, stat,
				 stat & 1U, 1, 5000);
	if (ret)
		return ret;

	nppt_w(eth, NPPT_SPA_CTRL, (port << 20) | 0x01U);
	nppt_w(eth, NPPT_SPA_DATA, val);
	return 0;
}

static int zx279132_spa_write_pkt_type(struct zx279132_eth *eth, u32 idx,
				       u32 val)
{
	u32 stat;
	int ret;

	ret = readl_poll_timeout(eth->nppt + NPPT_SPA_STAT, stat,
				 stat & 1U, 1, 5000);
	if (ret)
		return ret;

	nppt_w(eth, NPPT_SPA_CTRL, 0x04000000U | (idx & 0x1ffU));
	nppt_w(eth, NPPT_SPA_DATA, val);
	return readl_poll_timeout(eth->nppt + NPPT_SPA_STAT, stat,
				  stat & 1U, 1, 5000);
}

static int zx279132_ppu_init(struct zx279132_eth *eth)
{
	static const struct zx279132_ppu_insn insns[62] = {
		/* PC=0x00..0x09: CPU port 15 TX -> PON port 0 (goto 0x0a) or LAN unicast */
		{ 0x07000000U, 0x18280523U }, /* 0x00: SPR0 <= KEY[0x028] (outport) */
		{ 0x07004000U, 0x18100523U }, /* 0x01: SPR1 <= KEY[0x010] (qid) */
		{ 0x0707c000U, 0x18500523U }, /* 0x02: SPR31 <= KEY[0x050] (drop/sport/gem_id; load delay) */
		{ 0x02900000U, 0x80014005U }, /* 0x03: if outport == 0 goto 0x0a */
		{ 0x0107f000U, 0x00000520U }, /* 0x04: SPR31[24] <= 0 (clear drop bit) */
		{ 0x04000000U, 0x0000029bU }, /* 0x05: WB[0x029b] <= SPR0 (LAN outport; store delay) */
		{ 0x04000008U, 0x0000011bU }, /* 0x06: WB[0x011b] <= SPR1 (LAN qid) */
		{ 0x040000f8U, 0x0000051bU }, /* 0x07: WB[0x051b] <= SPR31 (commit KEY[0x050]) */
		{ 0x00180000U, 0x00000000U }, /* 0x08: END THREAD & FORWARD (LAN TX) */
		{ 0x00000000U, 0x00000000U }, /* 0x09: NOP */
		/* PC=0x0a..0x2b: CPU port 15 -> PON port 0 TX (OMCI & PON Data) */
		{ 0x07010000U, 0x18600523U }, /* 0x0a: SPR4 <= KEY[0x060] (BMU meta) */
		{ 0x0704c000U, 0x18680523U }, /* 0x0b: SPR19 <= KEY[0x068] (BMU meta) */
		{ 0x07024000U, 0x18d80523U }, /* 0x0c: SPR9 <= KEY[0x0d8] (gem_id, tcont_qid) */
		{ 0x0504a026U, 0x00000522U }, /* 0x0d: SPR18[18:16] <= SPR4[26:24] */
		{ 0x07014000U, 0x18380527U }, /* 0x0e: SPR4..5 <= KEY[0x038..0x043] (omci_l3, pkt_len) */
		{ 0x01050000U, 0x0000052fU }, /* 0x0f: SPR20[15:0] <= 0 (load delay) */
		{ 0x00000000U, 0x00000000U }, /* 0x10: NOP (load delay) */
		{ 0x05028224U, 0x40000520U }, /* 0x11: SPR10[1] <= SPR4[17] (omci_l3) */
		{ 0x0505002cU, 0x8000052dU }, /* 0x12: SPR20[13:0] <= SPR5[31:18] (pkt_len) */
		{ 0x02900050U, 0x4002a020U }, /* 0x13: if SPR10[1] (omci_l3) == 1 goto 0x15 */
		{ 0x020500a0U, 0x000101efU }, /* 0x14: SPR20[15:0] <= SPR20[15:0] + 4 (HW FCS) */
		{ 0x00000000U, 0x00000000U }, /* 0x15: NOP */
		{ 0x0700c000U, 0x18100523U }, /* 0x16: SPR3 <= KEY[0x010] */
		{ 0x07014000U, 0x18500527U }, /* 0x17: SPR4..5 <= KEY[0x050..0x057] */
		{ 0x0707c000U, 0x18400527U }, /* 0x18: SPR30..31 <= KEY[0x040..0x047] */
		{ 0x00000000U, 0x00000000U }, /* 0x19: NOP (load delay) */
		{ 0x0500ce4cU, 0x00000528U }, /* 0x1a: SPR3[15:7] <= SPR9[24:16] (PON qid) */
		{ 0x01013000U, 0x00000520U }, /* 0x1b: SPR4[24] <= 0 */
		{ 0x05014048U, 0x0000052fU }, /* 0x1c: SPR5[15:0] <= SPR9[15:0] (pon_gem_id) */
		{ 0x0507a4a0U, 0x0000052dU }, /* 0x1d: SPR30[31:18] <= SPR20[13:0] (pkt_len) */
		{ 0x0107d800U, 0x06002821U }, /* 0x1e: if omci_l3 == 1: SPR31[13:12] <= 3 (OMCI type) */
		{ 0x00000000U, 0x00000000U }, /* 0x1f: NOP (store delay for SPR30..31) */
		{ 0x04000000U, 0x0000029bU }, /* 0x20: WB[0x029b] <= SPR0 (outport=0) */
		{ 0x04000018U, 0x0000011bU }, /* 0x21: WB[0x011b] <= SPR3 (PON qid) */
		{ 0x04000028U, 0x0000051fU }, /* 0x22: WB[0x051f] <= SPR4..5 (pon_gem_id) */
		{ 0x040000f8U, 0x0000041fU }, /* 0x23: WB[0x041f] <= SPR30..31 (pkt_len, OMCI type) */
		{ 0x0707c000U, 0x18480527U }, /* 0x24: SPR30..31 <= KEY[0x048..0x04f] */
		{ 0x00000000U, 0x00000000U }, /* 0x25: NOP (load delay) */
		{ 0x0507809cU, 0x0000052bU }, /* 0x26: SPR30[11:0] <= SPR19[27:16] */
		{ 0x05079c94U, 0x00000521U }, /* 0x27: SPR30[15:14] <= SPR18[17:16] */
		{ 0x0507e69fU, 0x40000522U }, /* 0x28: SPR31[21:19] <= SPR19[31:29] */
		{ 0x00000000U, 0x00000000U }, /* 0x29: NOP (store delay) */
		{ 0x040000f8U, 0x0000049fU }, /* 0x2a: WB[0x049f] <= SPR30..31 (BMU meta) */
		{ 0x00180000U, 0x00000000U }, /* 0x2b: END THREAD & FORWARD (PON TX) */
		/* PC=0x2c..0x3d: PON port 0 & UNI ports 1..7 -> CPU port 15 RX */
		{ 0x07000000U, 0x18280523U }, /* 0x2c: SPR0 <= KEY[0x028] */
		{ 0x07004000U, 0x18100523U }, /* 0x2d: SPR1 <= KEY[0x010] */
		{ 0x0707c000U, 0x18500523U }, /* 0x2e: SPR31 <= KEY[0x050] (sport, gem_id) */
		{ 0x07010000U, 0x18380523U }, /* 0x2f: SPR4 <= KEY[0x038] (is_omci, trap_code) */
		{ 0x01000400U, 0x1e000525U }, /* 0x30: SPR0[7:2] <= 15 (CPU port 15) */
		{ 0x01004e03U, 0x26000528U }, /* 0x31: SPR1[15:7] <= 0x193 (CPU RX q3) */
		{ 0x0107f000U, 0x00000520U }, /* 0x32: SPR31[24] <= 0 */
		{ 0x02900026U, 0x400ec466U }, /* 0x33: if trap_code != 0x23 goto 0x36 */
		{ 0x01012000U, 0x02000520U }, /* 0x34: SPR4[16] <= 1 (is_omci = 1) */
		{ 0x00000000U, 0x00000000U }, /* 0x35: NOP (store delay for SPR4) */
		{ 0x04000020U, 0x0000039bU }, /* 0x36: WB[0x039b] <= SPR4 (is_omci) */
		{ 0x04000000U, 0x0000029bU }, /* 0x37: WB[0x029b] <= SPR0 (outport=15) */
		{ 0x04000008U, 0x0000011bU }, /* 0x38: WB[0x011b] <= SPR1 (qid=0x193) */
		{ 0x040000f8U, 0x0000051bU }, /* 0x39: WB[0x051b] <= SPR31 (sport, gem_id) */
		{ 0x00180000U, 0x00000000U }, /* 0x3a: END THREAD & FORWARD (CPU RX) */
		{ 0x00000000U, 0x00000000U }, /* 0x3b: NOP */
		{ 0x00000000U, 0x00000000U }, /* 0x3c: NOP */
		{ 0x00000000U, 0x00000000U }, /* 0x3d: NOP */
	};
	const u32 port_attrs[9] = {
		0x0010002cU,
		0x0031002cU, 0x0052002cU, 0x0073002cU, 0x0094002cU,
		0x00b5002cU, 0x00d6002cU, 0x00f7002cU,
		0x01f80000U | (cpu_start_pc & 0xffffU),
	};
	static const u32 filter_ports[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 15 };
	static const u32 pon_pkt_types[4] = { 0x100U, 0x180U, 0x101U, 0x181U };
	static const u32 cpu_pkt_types[4] = { 0x000U, 0x080U, 0x001U, 0x081U };
	u32 max_groups = eth->is_zx279133 ? 3072U : 4096U;
	u32 grp, slot, stat;
	int i, ret;

	set_clr_bits(eth->pps + 0x001c, 0, BIT(3));
	set_clr_bits(eth->pps + 0x09043c, 0x6U, 0);

	for (grp = 0; grp < max_groups; grp++) {
		ret = readl_poll_timeout(eth->pps + 0x090d04, stat,
					 stat & 1U, 0, 5000);
		if (ret)
			return ret;

		for (slot = 0; slot < 4; slot++) {
			u32 idx = grp * 4U + slot;
			u32 lo = idx < ARRAY_SIZE(insns) ? insns[idx].lo : 0x00000040U;
			u32 hi = idx < ARRAY_SIZE(insns) ? insns[idx].hi : 0x00180000U;

			writel(lo, eth->pps + 0x090d0c + slot * 8U);
			writel(hi, eth->pps + 0x090d0c + slot * 8U + 4U);
		}

		writel(grp, eth->pps + 0x090d00);
		ret = readl_poll_timeout(eth->pps + 0x090d00, stat,
					 stat & 1U, 0, 5000);
		if (ret)
			return ret;
	}

	for (i = 0; i < ARRAY_SIZE(port_attrs); i++) {
		ret = zx279132_spa_write_port_attr(eth, port_attrs[i]);
		if (ret)
			return ret;
	}

	for (i = 0; i < ARRAY_SIZE(pon_pkt_types); i++) {
		ret = zx279132_spa_write_pkt_type(eth, pon_pkt_types[i],
						  0x00f2802cU);
		if (ret)
			return ret;
	}
	for (i = 0; i < ARRAY_SIZE(cpu_pkt_types); i++) {
		ret = zx279132_spa_write_pkt_type(eth, cpu_pkt_types[i],
						  0x00f28000U |
						  (cpu_start_pc & 0x3fffU));
		if (ret)
			return ret;
	}

	for (i = 0; i < 64; i++) {
		ret = readl_poll_timeout(eth->pps + 0x0800d0, stat,
					 stat & 1U, 0, 5000);
		if (ret)
			return ret;
		writel(0, eth->pps + 0x0800d8);
		writel((u32)i, eth->pps + 0x0800d4);
	}
	ret = readl_poll_timeout(eth->pps + 0x0800d0, stat, stat & 1U, 0, 5000);
	if (ret)
		return ret;

	nppt_w(eth, 0x2040, 0x0fa0000cU);
	nppt_w(eth, 0x2044, 0x3e80000cU);
	for (i = 0; i < 4; i++)
		nppt_w(eth, 0x8284 + i * 4, 0x81008100U);

	if (eth->is_zx279133) {
		for (i = 0; i < ZX_MAX_NP_PORTS; i++) {
			ret = zx279132_spa_set_port_cfg1(eth, i);
			if (ret)
				return ret;
			ret = zx279132_spa_set_pkt_filter(eth, i);
			if (ret)
				return ret;
		}
	} else {
		for (i = 0; i < ARRAY_SIZE(filter_ports); i++) {
			ret = zx279132_spa_set_port_cfg1(eth, filter_ports[i]);
			if (ret)
				return ret;
			ret = zx279132_spa_set_pkt_filter(eth, filter_ports[i]);
			if (ret)
				return ret;
		}
	}

	/* Enable SMCT CRC generator (crc_en | pon_crc_en = 0x09) for HW FCS on PON data egress;
	 * OMCI frames use OMCI type = 3 so they bypass Ethernet FCS insertion.
	 * ZX279133 has half-size SMCT SRAM compared to ZX279132.
	 */
	nppt_w(eth, 0xc008, 0x00000009U);
	if (eth->is_zx279133) {
		nppt_w(eth, 0xc000, 0x00001fdfU);
		nppt_w(eth, 0xc004, 0x00001fffU); /* smct_mov_flag_th = max (no BMU DDR) */
		nppt_w(eth, 0xc028, 0x1fff1fffU);
		nppt_w(eth, 0xc02c, 0x1fff1fffU);
		nppt_w(eth, 0xc030, 0x1fff1fffU);
		nppt_w(eth, 0xc034, 0x1fff1fffU);
		nppt_w(eth, 0xc038, 0x1fff1c00U); /* vendor smct_init mc_th */
		for (i = 0; i < 8; i++)
			nppt_w(eth, 0xc03c + i * 4, 0x1fff1fffU);
		nppt_w(eth, 0xc05c, 0x00001fffU);
		nppt_w(eth, 0xc060, 0x1fff1fffU);
	} else {
		nppt_w(eth, 0xc000, 0x00003e00U);
		nppt_w(eth, 0xc004, 0x00003fffU);
		nppt_w(eth, 0xc05c, 0x3d003d00U);
	}
	return 0;
}

struct zx279132_eth *zx279132_eth_get_singleton(void)
{
	return READ_ONCE(zx279132_eth_singleton);
}

int zx279132_ppu_load_program(struct zx279132_eth *eth, u32 start_pc,
			      const struct zx279132_ppu_insn *insns,
			      size_t count)
{
	u32 start_grp, ngroups, max_insns, g, slot, stat;
	int ret;

	if (!eth || !insns || (start_pc & 3U))
		return -EINVAL;

	max_insns = eth->is_zx279133 ? 12288U : 16384U;
	if (start_pc + count > max_insns)
		return -EINVAL;

	start_grp = start_pc >> 2;
	ngroups = (u32)DIV_ROUND_UP(count, 4);

	for (g = 0; g < ngroups; g++) {
		u32 grp = start_grp + g;

		ret = readl_poll_timeout(eth->pps + 0x090d04, stat,
					 stat & 1U, 0, 5000);
		if (ret)
			return ret;

		for (slot = 0; slot < 4; slot++) {
			size_t idx = (size_t)g * 4U + slot;
			u32 lo = idx < count ? insns[idx].lo : 0x00000040U;
			u32 hi = idx < count ? insns[idx].hi : 0x00180000U;

			writel(lo, eth->pps + 0x090d0c + slot * 8U);
			writel(hi, eth->pps + 0x090d0c + slot * 8U + 4U);
		}

		writel(grp, eth->pps + 0x090d00);
		ret = readl_poll_timeout(eth->pps + 0x090d00, stat,
					 stat & 1U, 0, 5000);
		if (ret)
			return ret;
	}

	return 0;
}

int zx279132_spa_set_offload_active(struct zx279132_eth *eth, bool active)
{
	static const u32 port_specs[7] = {
		0x00100000U, /* port 0: PON */
		0x00310000U, /* port 1: LAN1 (1G, SMAC0) */
		0x00520000U, /* port 2: LAN2 */
		0x00730000U, /* port 3: LAN3 */
		0x00940000U, /* port 4: LAN4 */
		0x00b50000U, /* port 5: LAN1 (2.5G, XMAC0 / Chip_201) */
		0x00d60000U, /* port 6: LAN1 (2.5G, XMAC1) */
	};
	static const u32 pon_pkt_types[4] = { 0x100U, 0x180U, 0x101U, 0x181U };
	u32 pc = active ? ZX_PPU_PC_FAST_L3 : ZX_PPU_PC_CPU_RX;
	int i, ret = 0;

	if (!eth)
		return -ENODEV;

	mutex_lock(&eth->spa_lock);
	for (i = 0; i < ARRAY_SIZE(port_specs); i++) {
		ret = zx279132_spa_write_port_attr(eth, port_specs[i] | pc);
		if (ret)
			goto out_unlock;
	}

	for (i = 0; i < ARRAY_SIZE(pon_pkt_types); i++) {
		ret = zx279132_spa_write_pkt_type(eth, pon_pkt_types[i],
						  0x00f28000U | (pc & 0x3fffU));
		if (ret)
			goto out_unlock;
	}

out_unlock:
	mutex_unlock(&eth->spa_lock);
	return ret;
}

static int zx279132_usch_uopc_init(struct zx279132_eth *eth)
{
	u32 v, t;
	int ret;

	/* USCH: SP mode with shapers/DWRR disabled (matching SSCH) + queue aging + secsch0 mount */
	set_clr_bits(eth->nppt + 0x28000, 0x0cU, 0x73U);
	nppt_w(eth, 0x28004, 0x0ee6b280U);
	nppt_w(eth, 0x28024, 0x14U);
	nppt_w(eth, 0x28028, 0x400U);
	for (t = 0; t < 40; t++)
		nppt_w(eth, 0x28340 + t * 4U, 0x000000ffU);

	/* Initialize UOPC internal RAMs (UopcRegTable[7..8]: req bits[1:0]=3, done bits[17:16]==3) */
	v = nppt_r(eth, 0x30010);
	if (((v >> 16) & 0x3U) != 0x3U) {
		set_clr_bits(eth->nppt + 0x30010, 0x3U, 0);
		ret = readl_poll_timeout(eth->nppt + 0x30010, v,
					 ((v >> 16) & 0x3U) == 0x3U, 1, 5000);
		if (ret)
			dev_warn(eth->dev, "UOPC RAM init status=0x%08x\n", v);
	}

	/* tm_uopc_initial(): XG-PON 17-T-CONT mode (tcont_mode = 0, T-CONTs 0..16) */
	ret = readl_poll_timeout(eth->nppt + 0x30000, v, !(v & BIT(3)), 1, 5000);
	if (ret)
		return ret;
	set_clr_bits(eth->nppt + 0x30000, BIT(3), 0x38U);
	ret = readl_poll_timeout(eth->nppt + 0x30000, v, !(v & BIT(3)), 1, 5000);
	if (ret)
		return ret;

	/* txd_fifo_depth = {8, 10, 9} */
	nppt_w(eth, 0x30200, (nppt_r(eth, 0x30200) & 0xff000000U) | 0x00090a08U);
	/* txd_fifo_en: enable T-CONTs 0..16, disable 17..39 */
	nppt_w(eth, 0x30204, 0x0001ffffU);
	set_clr_bits(eth->nppt + 0x30208, 0, 0xffU);
	/* txd_fifo_sel: t0->0, t1..8->1, t9..16->2 */
	nppt_w(eth, 0x3020c, 0xaaa95554U);
	set_clr_bits(eth->nppt + 0x30210, 0x2U, 0x3U);
	/* txd_fifo_base_addr[0..16]: cumulative sum 0,8,18,28,38,48,58,68,78,88,97,106,115,124,133,142,151 */
	nppt_w(eth, 0x30218, 0x1c120800U);
	nppt_w(eth, 0x3021c, 0x443a3026U);
	nppt_w(eth, 0x30220, 0x6a61584eU);
	nppt_w(eth, 0x30224, 0x8e857c73U);
	set_clr_bits(eth->nppt + 0x30228, 0x97U, 0xffU);
	/* txd_fifio_pre_afull_gap = {0x10, 0x10, 0x10} (XG-PON) */
	set_clr_bits(eth->nppt + 0x30254, 0x00100010U, 0x0fff0fffU);
	set_clr_bits(eth->nppt + 0x30258, 0x00000010U, 0x00000fffU);
	/* burst_num = {6, 6, 6} */
	nppt_w(eth, 0x3004c, (nppt_r(eth, 0x3004c) & 0xff000000U) | 0x00060606U);

	/* Strobe init_tcont_req (bit 3) to latch UOPC T-CONT TXD FIFO table */
	set_clr_bits(eth->nppt + 0x30000, BIT(3), 0);
	ret = readl_poll_timeout(eth->nppt + 0x30000, v, !(v & BIT(3)), 1, 5000);
	if (ret)
		return ret;
	set_clr_bits(eth->nppt + 0x30004, BIT(0), 0);
	return 0;
}

static int zx279132_np_reset_and_init(struct zx279132_eth *eth)
{
	u32 v, q, orig_rst, qmg_mask;
	int ret;

	/* TopCRM mux & gates: align ZX279133 NPPT clock with vendor plat_132.ko
	 * (cci_aclk=688M, pon_nppt_clk mux=6 -> 0x06711277, woe/core/tm=7, clear LP div BIT(28)).
	 * On U-Boot ZX279133 mux=7 throttles NPPT and causes SDET pona FIFO drops under 10G bursts.
	 */
	if (eth->is_zx279133) {
		set_clr_bits(eth->topcrm + 0x04, 0x70U, 0);
		set_clr_bits(eth->topcrm + 0x0c, 0x06700077U, 0x17700077U);
	} else {
		set_clr_bits(eth->topcrm + 0x04, 0x30U, 0);
		set_clr_bits(eth->topcrm + 0x0c, 0x07700033U, 0);
	}
	set_clr_bits(eth->topcrm + 0x44, 0x311U, 0);
	set_clr_bits(eth->topcrm + 0x48, 0x1fd7U, 0);
	udelay(100);

	/* GEPHY APB enable bits while preserving upper refclk strap bits */
	v = readl(eth->gephy + 0x200018);
	if ((v & 0x1ffU) != 0x1ffU) {
		writel(v | 0x1ffU, eth->gephy + 0x200018);
		mdelay(5);
	}

	orig_rst = nppt_r(eth, NPPT_RST_CTRL);
	dev_info(eth->dev,
		 "U-Boot pre-reset NP: rst=0x%08x greg68=0x%08x greg6c=0x%08x red78=0x%08x sipc0=0x%08x sipc10=0x%08x smct0=0x%08x smct8=0x%08x isu0=0x%08x isu40=0x%08x odma0=0x%08x ssch0=0x%08x ssch4=0x%08x bmu0=0x%08x\n",
		 orig_rst, nppt_r(eth, 0x0068), nppt_r(eth, 0x006c),
		 nppt_r(eth, 0x20078), nppt_r(eth, 0x04000), nppt_r(eth, 0x04010),
		 nppt_r(eth, 0x0c000), nppt_r(eth, 0x0c008),
		 nppt_r(eth, 0x10000), nppt_r(eth, 0x10040),
		 nppt_r(eth, 0x14000), nppt_r(eth, 0x2c000), nppt_r(eth, 0x2c004),
		 nppt_r(eth, 0x3c000));
	dev_info(eth->dev,
		 "U-Boot pre-reset NP2: r20004=0x%08x r20344=0x%08x r24000=0x%08x r24014=0x%08x r24018=0x%08x r24060=0x%08x\n",
		 nppt_r(eth, 0x20004), nppt_r(eth, 0x20344),
		 nppt_r(eth, 0x24000), nppt_r(eth, 0x24014),
		 nppt_r(eth, 0x24018), nppt_r(eth, 0x24060));
	dev_info(eth->dev,
		 "U-Boot pre-reset IDM: ctrl=0x%08x cfg=0x%08x r10=0x%08x r38=0x%08x r70=0x%08x r90=0x%08x r94=0x%08x ppu43c=0x%08x\n",
		 idm_r(eth, IDM_CTRL), idm_r(eth, IDM_RING_CFG),
		 idm_r(eth, 0x010), idm_r(eth, 0x038), idm_r(eth, 0x070),
		 idm_r(eth, 0x090), idm_r(eth, 0x094),
		 readl(eth->pps + 0x09043c));

	/* Stop U-Boot SIPC RX/TX and mask all IDM interrupts before resetting rings */
	nppt_w(eth, NPPT_SIPC_CTRL, 2U);
	idm_w(eth, IDM_INT_MASK, 0xffffffffU);

	/* Ensure PPS reset bits are deasserted without re-triggering destructive PPS RAM BIST */
	v = readl(eth->pps + 0x000c);
	if ((v & 0x7abffU) != 0x7abffU) {
		writel(v | 0x7abffU, eth->pps + 0x000c);
		mdelay(2);
	}
	ret = readl_poll_timeout(eth->pps + 0x040008, v,
				 (v & 0x1fU) == 0x1fU, 25, 20000);
	if (ret) {
		dev_err(eth->dev, "PPS SE_PARSER init timeout (0x%08x)\n", v);
		return ret;
	}
	ret = readl_poll_timeout(eth->pps + 0x048084, v,
				 (v & 0x1U) == 0x1U, 25, 20000);
	if (ret) {
		dev_err(eth->dev, "PPS SE_SMMU0 init timeout (0x%08x)\n", v);
		return ret;
	}

	if (nppt_r(eth, NPPT_RST_CTRL) != 0xffffffffU) {
		nppt_w(eth, NPPT_RST_CTRL, 0xffffffffU);
		udelay(100);
	}
	ret = readl_poll_timeout(eth->nppt + NPPT_GREG_INIT_STAT, v,
				 (v & 0x1fdU) == 0x1fdU, 25, 20000);
	if (ret) {
		dev_err(eth->dev, "greg_init timeout (0x%08x)\n", v);
		return ret;
	}

	/* Ensure NPPT internal SMAC & XMAC work clock gates are open (np.ko AgcRegTable[14..15]) */
	set_clr_bits(eth->nppt + 0x2c0014, 0x01ffffffU, 0);
	set_clr_bits(eth->nppt + 0x2c0018, 0x0fffffffU, 0);

	/* Vendor np.ko sipc_init(): rxsop_fifo_gap_cfg = 0x1042 (prevents early SDET backpressure) */
	nppt_w(eth, 0x04010, 0x00001042U);

	/* Ensure GREG BP size/threshold & vendor ISU/ODMA state */
	nppt_w(eth, 0x0068, 0x28000800U);
	if (!eth->is_zx279133)
		nppt_w(eth, 0x006c, 0x000005eeU);
	nppt_w(eth, 0x20078, 0x000005eeU);
	/* Vendor np.ko isu_init(): reset ISU rings, DWRR weights (2,2,1,1), ring_gap=3 on ZX279133 */
	nppt_w(eth, 0x10004, 0x7U);
	ret = readl_poll_timeout(eth->nppt + 0x10004, v, !(v & 0x7U), 1, 5000);
	if (ret)
		dev_warn(eth->dev, "ISU ring init timeout (0x%08x)\n", v);
	nppt_w(eth, 0x10000, 0x0aU);
	nppt_w(eth, 0x10040, 0x01010202U);
	if (eth->is_zx279133)
		nppt_w(eth, 0x1010c, 0x00000003U);
	set_clr_bits(eth->nppt + 0x14000, BIT(0), 0);

	/* Vendor greg_smac_mask_runt_err(): mask runt errors on SMAC0..3/6 & XMAC0/1 */
	for (q = 0; q < 4U; q++)
		set_clr_bits(eth->nppt + 0x0034U + q * 4U, 0x40000U, 0);
	set_clr_bits(eth->nppt + 0x004cU, 0x10000U, 0);
	set_clr_bits(eth->nppt + 0x00d0U, 0x410U, 0);
	set_clr_bits(eth->nppt + 0x00d4U, 0x410U, 0);

	/* QMG ERAM init (BMU=0 on-chip SMCT SRAM mode; WOE uses its own DDR BP) */
	qmg_mask = eth->is_zx279133 ? 0x1fU : 0xfU;
	nppt_w(eth, 0x3c000, 0);
	if (eth->is_zx279133) {
		/* Match vendor woe_pre_init -> tm_qmg_init order: enable WOE clocks
		 * and EXT 16B descriptor mode BEFORE QMG RAM init.
		 */
		set_clr_bits(eth->nppt + 0x2c0000U, BIT(22) | BIT(23), 0);
		nppt_w(eth, 0x018cU, 1U);          /* NPPT_WOE_GLB_EXT_MODE = 1 */
		nppt_w(eth, 0x0190U, 0U);          /* NPPT_WOE_GLB_DESC_MODE = 0 (16B EXT) */
		nppt_w(eth, 0x0194U, 0x00000100U); /* ring 0 -> band 0, ring 2 -> band 1 */
		nppt_w(eth, 0x0198U, 0U);          /* NPPT_WOE_GLB_BAND_DROP_EN = 0 */

		/* Partition 160 KiB QMG SERAM (wifi_use_seram=1): 0x3000 normal +
		 * 0x1000 dedicated on-chip WOE 16B EXT descriptors.
		 * Keep off-chip spill disabled (BIT(31)=0) when BMU=0.
		 */
		nppt_w(eth, 0x24060, 0x40003000U); /* all_des_in_max=0x4000, des_in_max=0x3000 */
		nppt_w(eth, 0x24014, 0x2bb82fa0U); /* up_wm=0x2bb8, wm=0x2fa0 */
		nppt_w(eth, 0x24018, 0x00000000U); /* des_dn_out_en=0, des_out_max=0 (BMU=0) */
		nppt_w(eth, 0x24020, 0x00000fa0U); /* des_woe_qmg_out_en=0, woe_des_in_share_th=0x0fa0 (4000) */
	} else {
		nppt_w(eth, 0x24060, 0x5000U);
		nppt_w(eth, 0x24014, 0x4bb84fa0U);
		nppt_w(eth, 0x24018, 0);
	}
	nppt_w(eth, NPPT_QMG_CTRL, qmg_mask);
	ret = readl_poll_timeout(eth->nppt + NPPT_QMG_STAT, v,
				 (v & qmg_mask) == qmg_mask, 10, 10000);
	if (ret) {
		dev_err(eth->dev, "QMG ERAM init timeout (0x%08x)\n", v);
		return ret;
	}

	/* TM / RED queue tables: tuned zero-drop watermarks on ZX279133 */
	if (eth->is_zx279133) {
		nppt_w(eth, 0x20004, 0x000000fcU);
		/* dn_port_not_movetoout_en: keep UNI dn ports (1..6) in RAM-IN when BMU=0 */
		nppt_w(eth, 0x200ec, 0x0000017eU);
		nppt_w(eth, 0x20040, 0x00001f40U);
		nppt_w(eth, 0x20044, 0x0fff0fffU);
		nppt_w(eth, 0x20048, 0x0fff0fffU);
		nppt_w(eth, 0x20050, 0x0000ffffU);
		nppt_w(eth, 0x20060, 0x10003fffU);
		nppt_w(eth, 0x20064, 0x00003fffU);
		nppt_w(eth, 0x20068, 0x00010001U);
		nppt_w(eth, 0x2006c, 0x0000ffffU);
		nppt_w(eth, 0x20070, 0x0600ffffU);
		nppt_w(eth, 0x20074, 0x14007fffU);
		nppt_w(eth, 0x20084, 0x7fff7fffU);
		/* RED[44] woe_desc_watermark=0x0f00 (3840 < 4000 QMG share th, >= 3584 queue max) */
		nppt_w(eth, 0x20088, 0x0f007fffU);
		nppt_w(eth, 0x2024c, 0x000a0001U);
		nppt_w(eth, 0x20010, 0x00100110U);
		for (q = 0; q < 6U; q++) {
			nppt_w(eth, 0x20260 + q * 4U, 0x00140100U);
			nppt_w(eth, 0x20354 + q * 4U, 0x00100110U);
			nppt_w(eth, 0x20368 + q * 4U, 0x00000100U);
		}
		nppt_w(eth, 0x20278, 0x70006000U);
		nppt_w(eth, 0x20344, 0x00007fffU);
		nppt_w(eth, 0x20348, 0x01903fffU);
		nppt_w(eth, 0x2034c, 0x02587fffU);
	} else {
		nppt_w(eth, 0x20004, 4U);
		nppt_w(eth, 0x20084, 0x4eff4effU);
		nppt_w(eth, 0x20088, 0x4effU);
	}

	/* Table 0: output buffer queue RED table */
	for (q = 0; q <= 0x190U; q++) {
		u32 cfg = eth->is_zx279133 ? zx279133_red_out_q_cfg(q) : 0U;

		ret = zx279132_tm_red_write(eth, q, cfg, 0, 0, 0);
		if (ret)
			return ret;
	}
	/* Table 2: in_buffer_queue_cfg (cmd = q | (2 << 22), min | (max << 14)) */
	if (eth->is_zx279133) {
		for (q = 0; q <= 0x190U; q++) {
			u32 cfg = zx279133_red_in_q_cfg(q);

			ret = zx279132_tm_red_write(eth, q | 0x00800000U, cfg,
						    cfg ? 0xf0000000U : 0U,
						    cfg ? 0xffffffffU : 0U,
						    cfg ? 0x000fffffU : 0U);
			if (ret)
				return ret;
		}
	} else {
		for (q = 0; q < 0x190U; q++) {
			u32 cfg = (q >= 0x140U) ? 0x040000b0U : 0x04000020U;

			ret = zx279132_tm_red_write(eth, q | 0x00800000U,
						    cfg, 0, 0, 0);
			if (ret)
				return ret;
		}
		ret = zx279132_tm_red_write(eth, 0x190U | 0x00800000U,
					    0x010000b0U, 0, 0, 0);
		if (ret)
			return ret;
	}
	/* Table 4: buffer_queue_cfg (cmd = q | (4 << 22)) */
	for (q = 0; q <= 0x190U; q++) {
		if (eth->is_zx279133)
			ret = zx279132_tm_red_write(eth, q | 0x01000000U,
						    0x00003fffU, 0x3fff0000U,
						    0x3fff3fffU, 0x00003fffU);
		else
			ret = zx279132_tm_red_write(eth, q | 0x01000000U,
						    0xff803fffU, 0x0100ff80U,
						    0x00100200U, 0x00000020U);
		if (ret)
			return ret;
	}

	if (!eth->is_zx279133) {
		nppt_w(eth, 0x20040, 0x1fffU);
		nppt_w(eth, 0x20050, 0x1fffU);
		nppt_w(eth, 0x20060, 0x1fffU);
		nppt_w(eth, 0x20064, 0x1fffU);
		nppt_w(eth, 0x20068, 0x1fffU);
		set_clr_bits(eth->nppt + 0x2c000, 0x3000U, BIT(0));
	} else {
		nppt_w(eth, NPPT_TM_SSCH_CLK_FREQ, 0x0ee6b280U);
		nppt_w(eth, NPPT_TM_SSCH_AGE_CFG0, 0x00000814U);
		nppt_w(eth, NPPT_TM_SSCH_AGE_CFG1, 0x00000400U);
		nppt_w(eth, NPPT_TM_SSCH_Q_EN, 0x00000000U);
		set_clr_bits(eth->nppt + NPPT_TM_SSCH_CTRL, 0x3003U, 0);
		nppt_w(eth, 0x343d0, 0x00000808U);
	}
	nppt_w(eth, 0x343c4, 0);

	ret = zx279132_usch_uopc_init(eth);
	if (ret) {
		dev_err(eth->dev, "USCH/UOPC init failed: %d\n", ret);
		return ret;
	}

	ret = zx279132_ppu_init(eth);
	if (ret) {
		dev_err(eth->dev, "PPU init failed: %d\n", ret);
		return ret;
	}

	dev_info(eth->dev,
		 "NP/PPS ready: pps_rst=0x%05x parser=0x%02x smmu0=0x%x greg=0x%03x rst=0x%08x greg68=0x%08x greg6c=0x%08x red40=0x%08x uopc10=0x%08x isu0=0x%08x odma0=0x%08x ssch0=0x%08x usch0=0x%08x uopc0=0x%08x\n",
		 readl(eth->pps + 0x000c), readl(eth->pps + 0x040008),
		 readl(eth->pps + 0x048084), nppt_r(eth, NPPT_GREG_INIT_STAT),
		 nppt_r(eth, NPPT_RST_CTRL), nppt_r(eth, 0x0068),
		 nppt_r(eth, 0x006c), nppt_r(eth, 0x20040),
		 nppt_r(eth, 0x30010), nppt_r(eth, 0x10000),
		 nppt_r(eth, 0x14000), nppt_r(eth, 0x2c000),
		 nppt_r(eth, 0x28000), nppt_r(eth, 0x30000));

	return 0;
}

static void zx279132_mac_reset_bits(struct zx279132_eth *eth, u32 mask)
{
	set_clr_bits(eth->nppt + NPPT_RST_CTRL, 0, mask);
	udelay(400);
	set_clr_bits(eth->nppt + NPPT_RST_CTRL, mask, 0);
	udelay(100);
}

/* ---------- IDM Memory & HW Setup ---------- */

struct zx279132_bp_pool_res {
	struct device *dev;
	void *va;
	dma_addr_t pa;
	size_t size;
};

static void zx279132_free_bp_pool(void *data)
{
	struct zx279132_bp_pool_res *res = data;

	if (!res->va)
		return;
	dma_unmap_single(res->dev, res->pa, res->size, DMA_FROM_DEVICE);
	free_pages_exact(res->va, res->size);
	kfree(res);
}

static void *zx279132_alloc_bp_pool(struct device *dev, size_t size,
				    dma_addr_t *pa, bool *cached)
{
	struct zx279132_bp_pool_res *res;
	void *va;
	dma_addr_t dma;

	va = alloc_pages_exact(size, GFP_KERNEL | __GFP_ZERO);
	if (va) {
		dma = dma_map_single(dev, va, size, DMA_FROM_DEVICE);
		if (!dma_mapping_error(dev, dma) &&
		    !upper_32_bits(dma + size - 1)) {
			res = kzalloc(sizeof(*res), GFP_KERNEL);
			if (res) {
				res->dev = dev;
				res->va = va;
				res->pa = dma;
				res->size = size;
				if (!devm_add_action_or_reset(dev,
						zx279132_free_bp_pool, res)) {
					*pa = dma;
					*cached = true;
					return va;
				}
				kfree(res);
			}
			dma_unmap_single(dev, dma, size, DMA_FROM_DEVICE);
		} else if (!dma_mapping_error(dev, dma)) {
			dma_unmap_single(dev, dma, size, DMA_FROM_DEVICE);
		}
		free_pages_exact(va, size);
	}

	*cached = false;
	return dmam_alloc_coherent(dev, size, pa, GFP_KERNEL);
}

#define ZX_DDR_BASE_PA		0x80000000ULL
#define ZX_DDR_BASE_PFN		PHYS_PFN(ZX_DDR_BASE_PA)
#define ZX_DDR_MAX_PFNS		0x80000U

static struct page *zx279132_alloc_norm_page(struct zx279132_eth *eth,
					     u32 *pa_out)
{
	struct page *page;
	dma_addr_t dma;
	u32 rel_pfn;

	page = page_pool_dev_alloc_pages(eth->norm_page_pool);
	if (unlikely(!page))
		return NULL;

	dma = page_pool_get_dma_addr(page);
	if (unlikely(upper_32_bits(dma) || dma < ZX_DDR_BASE_PA ||
		     (dma & ~PAGE_MASK))) {
		page_pool_put_full_page(eth->norm_page_pool, page, false);
		return NULL;
	}

	rel_pfn = (u32)(PHYS_PFN(dma) - ZX_DDR_BASE_PFN);
	if (unlikely(rel_pfn >= ZX_DDR_MAX_PFNS ||
		     __test_and_set_bit(rel_pfn, eth->norm_in_hw))) {
		page_pool_put_full_page(eth->norm_page_pool, page, false);
		return NULL;
	}

	*pa_out = (u32)dma;
	return page;
}

static void zx279132_cleanup_norm_pool(struct zx279132_eth *eth)
{
	unsigned long bit;

	if (!eth->norm_page_pool)
		return;

	if (eth->norm_in_hw) {
		for_each_set_bit(bit, eth->norm_in_hw, ZX_DDR_MAX_PFNS) {
			__clear_bit(bit, eth->norm_in_hw);
			page_pool_put_full_page(eth->norm_page_pool,
						pfn_to_page(ZX_DDR_BASE_PFN + bit),
						false);
		}
	}

	page_pool_destroy(eth->norm_page_pool);
	eth->norm_page_pool = NULL;
}

void zx279132_eth_set_wifi_dev(struct zx279132_eth *eth, u8 slot,
			       struct net_device *dev, u8 band)
{
	if (!eth || slot >= ZX_WIFI_MAX_SLOTS)
		return;

	WRITE_ONCE(eth->wifi_slot_band[slot], band ? 1U : 0U);
	rcu_assign_pointer(eth->wifi_devs[slot], dev);
}

static int zx279132_idm_init(struct zx279132_eth *eth)
{
	struct device *dev = eth->dev;
	struct page_pool_params pp_params = {
		.order = 0,
		.flags = PP_FLAG_DMA_MAP | PP_FLAG_DMA_SYNC_DEV,
		.pool_size = ZX_BP_RING_DEPTH,
		.nid = NUMA_NO_NODE,
		.dev = dev,
		.napi = &eth->napi,
		.dma_dir = DMA_FROM_DEVICE,
		.max_len = ZX_BP_NORM_MAX_LEN,
		.offset = ZX_RX_HEADROOM,
	};
	u32 i, v;

	eth->norm_in_hw = devm_bitmap_zalloc(dev, ZX_DDR_MAX_PFNS, GFP_KERNEL);
	if (!eth->norm_in_hw)
		return -ENOMEM;

	eth->norm_page_pool = page_pool_create(&pp_params);
	if (IS_ERR(eth->norm_page_pool)) {
		int err = PTR_ERR(eth->norm_page_pool);

		eth->norm_page_pool = NULL;
		return err;
	}

	eth->norm_bp_va = dmam_alloc_coherent(dev, ZX_BP_RING_DEPTH * sizeof(__be32),
					      &eth->norm_bp_pa, GFP_KERNEL);
	eth->jumbo_bp_va = dmam_alloc_coherent(dev, ZX_BP_RING_DEPTH * sizeof(__be32),
					       &eth->jumbo_bp_pa, GFP_KERNEL);
	eth->jumbo_pool_size = ZX_BP_JUMBO_CNT * ZX_BP_JUMBO_STRIDE;
	eth->jumbo_pool_va = zx279132_alloc_bp_pool(dev, eth->jumbo_pool_size,
						    &eth->jumbo_pool_pa,
						    &eth->jumbo_pool_cached);
	eth->tx_rings_size = ZX_TX_QUEUES * ZX_RING_DESC_DEPTH *
			     sizeof(struct zx279132_idm_tx_desc);
	eth->tx_rings_va = dmam_alloc_coherent(dev, eth->tx_rings_size,
					       &eth->tx_rings_pa, GFP_KERNEL);
	eth->rx_rings_size = ZX_RX_QUEUES * ZX_RING_DESC_DEPTH *
			     sizeof(struct zx279132_idm_rx_desc);
	eth->rx_rings_va = dmam_alloc_coherent(dev, eth->rx_rings_size,
					       &eth->rx_rings_pa, GFP_KERNEL);

	if (!eth->norm_bp_va || !eth->jumbo_bp_va ||
	    !eth->jumbo_pool_va || !eth->tx_rings_va || !eth->rx_rings_va) {
		dev_err(dev, "failed to allocate IDM coherent rings/pools\n");
		zx279132_cleanup_norm_pool(eth);
		return -ENOMEM;
	}

	if (upper_32_bits(eth->norm_bp_pa) || upper_32_bits(eth->jumbo_bp_pa) ||
	    upper_32_bits(eth->jumbo_pool_pa + eth->jumbo_pool_size - 1) ||
	    upper_32_bits(eth->tx_rings_pa) || upper_32_bits(eth->rx_rings_pa)) {
		dev_err(dev, "IDM coherent allocation above 4 GiB\n");
		zx279132_cleanup_norm_pool(eth);
		return -ERANGE;
	}

	for (i = 0; i < ZX_BP_NORM_CNT; i++) {
		u32 pa;

		if (!zx279132_alloc_norm_page(eth, &pa)) {
			dev_err(dev, "failed to populate IDM norm page pool (%u/%u)\n",
				i, ZX_BP_NORM_CNT);
			zx279132_cleanup_norm_pool(eth);
			return -ENOMEM;
		}
		eth->norm_bp_va[i] = cpu_to_be32(pa);
	}
	eth->norm_wr_idx = ZX_BP_NORM_CNT;

	for (i = 0; i < ZX_BP_JUMBO_CNT; i++)
		eth->jumbo_bp_va[i] = cpu_to_be32((u32)(eth->jumbo_pool_pa +
							i * ZX_BP_JUMBO_STRIDE));
	eth->jumbo_wr_idx = ZX_BP_JUMBO_CNT;

	eth->idm_mask_shadow = 0xffffffffU;
	idm_w(eth, IDM_INT_MASK, 0xffffffffU);
	/* Reset IDM only so U-Boot TFTP ring indices and BP FIFOs start at zero */
	zx279132_mac_reset_bits(eth, NPPT_RST_IDM);
	idm_w(eth, IDM_INT_MASK, 0xffffffffU);
	idm_w(eth, IDM_INT_ROUTE_CPU, IDM_CPU_IRQ_MASK);
	idm_w(eth, 0x048, 0U);
	idm_w(eth, 0x04c, 0U);
	idm_w(eth, 0x050, 0U);

	v = (idm_r(eth, IDM_CTRL) & 0x800fffffU) | 0x01ff0007U;
	idm_w(eth, IDM_CTRL, v);

	/* CCI-400 AxCACHE/AxPROT coherent snooping */
	idm_w(eth, 0x054, 0x06060606U);
	idm_w(eth, 0x058, 0x00060606U);
	idm_w(eth, 0x05c, 0x07070707U);
	idm_w(eth, 0x060, 0x07070707U);
	idm_w(eth, 0x3fc, 0x00000f49U);
	idm_w(eth, 0x0bc, 0);
	idm_w(eth, 0x2c8, (idm_r(eth, 0x2c8) & 0xc0ffffffU) | 0x12000000U);
	idm_w(eth, IDM_RX_HEADROOM, ZX_RX_HEADROOM);
	idm_w(eth, 0x10c, 0x100U);
	idm_w(eth, 0x110, 0x100U);
	if (eth->is_zx279133)
		idm_w(eth, 0x5c0, 0x7U);
	idm_w(eth, 0x010, 0x80U);
	for (i = 0x014U; i <= 0x034U; i += 4U)
		idm_w(eth, i, 0x00800080U);
	idm_w(eth, 0x038, 0xc350U);
	idm_w(eth, 0x070, 0x3e8U);
	idm_w(eth, 0x074, 0x210U);
	idm_w(eth, 0x090, 0x14U);
	idm_w(eth, 0x094, 0x1U);

	idm_w(eth, IDM_NORM_BP_RING_PA, (u32)eth->norm_bp_pa);
	idm_w(eth, IDM_JUMBO_BP_RING_PA, (u32)eth->jumbo_bp_pa);
	dma_wmb();
	{
		u32 norm_rem = ZX_BP_NORM_CNT;
		u32 jumbo_rem = ZX_BP_JUMBO_CNT;

		while (norm_rem > 0 || jumbo_rem > 0) {
			u32 nc = min_t(u32, norm_rem, 0x3ffU);
			u32 jc = min_t(u32, jumbo_rem, 0x3ffU);

			idm_w(eth, IDM_BP_ADD, nc | (jc << 16));
			norm_rem -= nc;
			jumbo_rem -= jc;
		}
	}
	idm_w(eth, 0x0c0, 0);

	idm_w(eth, IDM_CTRL, idm_r(eth, IDM_CTRL) & 0x8fffffffU);
	idm_w(eth, IDM_RING_CFG, 0x04000000U);
	idm_w(eth, IDM_TX_RING_PA, (u32)eth->tx_rings_pa);
	idm_w(eth, IDM_RX_RING_PA, (u32)eth->rx_rings_pa);

	eth->tx_hw_done_last = idm_r(eth, IDM_CPU_TX_DONE) & 0xffffU;
	dev_info(dev,
		 "IDM ready: ctrl=0x%08x cfg=0x%08x norm_bp=0x%x jumbo_bp=0x%x tx_done=0x%x\n",
		 idm_r(eth, IDM_CTRL), idm_r(eth, IDM_RING_CFG),
		 idm_r(eth, IDM_NORM_BP_FREE), idm_r(eth, IDM_JUMBO_BP_FREE),
		 eth->tx_hw_done_last);
	return 0;
}

/* ---------- SMAC1..3 (1G) & XMAC0/1 / XPCS0/1 / UNI-SerDes0/1 (2.5G) ---------- */

#define ZX_NPPT_XMAC_BASE(id)		(0x140000U + ((u32)(id) << 18))
#define ZX_XPCS_BASE(eth, id)		((eth)->xpcs + ((u32)(id) << 24))
#define ZX_NPPT_RST_XMAC(id)		BIT(10 + (id))
#define ZX_NPPT_SOPC_XMAC_ACK_ST(id)	(0x342a4U + (u32)(id) * 4U)
#define ZX_NPPT_SOPC_XMAC_SEND_EN(id)	(0x342c0U + (u32)(id) * 4U)
#define ZX_NPPT_SOPC_HALF_XMAC(id)	BIT(4 + (id))
#define ZX_NPPT_GLB_PCS_LINK(id)	BIT(id)

static void zx279132_sopc_send_enable(struct zx279132_eth *eth, u8 mac_id)
{
	u32 v;

	readl_poll_timeout_atomic(eth->nppt + 0x34000 + (0xa5U + mac_id) * 4U,
				  v, v & 1U, 50, 10000);
	nppt_w(eth, 0x34000 + (0xacU + mac_id) * 4U, 1U);
}

static void zx279132_smac_init(struct zx279132_eth *eth, u8 mac_id)
{
	u32 base = NPPT_SMAC_BASE(mac_id);
	u32 uni_off = (mac_id + 5U) * 4U;

	set_clr_bits(eth->nppt + uni_off, 0, ~0xfc7fffffU);
	nppt_w(eth, base + 0x000, 0x00ba2203U);
	zx279132_mac_reset_bits(eth, BIT(mac_id));
	nppt_w(eth, base + 0x000, 0x00ba2200U);
	nppt_w(eth, base + 0x004, 0x3fffU);
	nppt_w(eth, base + 0x008, 0x80000001U);
	set_clr_bits(eth->nppt + base + 0xb00, 0x200U, 0);
	nppt_w(eth, base + 0x0e0, 0x00011200U);
	set_clr_bits(eth->nppt + base + 0xd00, 0x2U, 0);
	set_clr_bits(eth->nppt + base + 0xd30, 0x20U, 0);
	set_clr_bits(eth->nppt + NPPT_SOPC_HALF_MODE, 0, BIT(mac_id));
	zx279132_sopc_send_enable(eth, mac_id);
}

static void zx279132_uni_serdes_program(struct zx279132_eth *eth, u8 xmac_id,
					bool hsgmii)
{
	/* Vendor plat_132.ko uni_serdes0/1_mode_set(): mode 0 (SGMII 1.25G) vs mode 1 (HSGMII 3.125G) */
	static const u32 serdes_base_regs[27] = {
		0x04b11002U, 0x05168003U, 0x212a0b66U, 0x047ba080U,
		0x0000000fU, 0x00000000U, 0x00000000U, 0x00000000U,
		0x00000000U, 0x0c010000U, 0x00a07020U, 0x00000220U,
		0x00600000U, 0x00842108U, 0x00000000U, 0x00000000U,
		0x00000000U, 0x08000000U, 0x00000030U, 0x00000000U,
		0x00800e00U, 0x40000142U, 0x28b80050U, 0x00000000U,
		0x0080c800U, 0x00000000U, 0x0000e066U,
	};
	void __iomem *lane = eth->serdes + (xmac_id ? 0x200U : 0x000U);
	u32 rst_hi = xmac_id ? BIT(7) : BIT(9);
	u32 rst_lo = xmac_id ? BIT(6) : BIT(8);
	u32 clk_keep = xmac_id ? 0U : BIT(5);
	u32 v;
	int i, ret;

	/* Assert reset on target lane while preserving other bits (including BIT(5)) in +0x400 */
	set_clr_bits(lane + 0x000, 0, BIT(12));
	set_clr_bits(eth->serdes + 0x400, clk_keep, rst_hi | rst_lo);
	mdelay(2);

	for (i = 0; i < ARRAY_SIZE(serdes_base_regs); i++) {
		u32 val = serdes_base_regs[i];

		if (xmac_id && i == 22)
			val = 0x08b80050U;
		if (hsgmii) {
			if (i == 0)
				val = 0x04b25002U;
			else if (i == 1)
				val = 0x05368003U;
			else if (i == 2)
				val = 0x213a0b66U;
			else if (i == 24)
				val = 0x00a0c800U;
		}
		if (i == 0)
			val &= ~BIT(12);
		writel(val, lane + i * 4U);
	}

	set_clr_bits(eth->serdes + 0x400, clk_keep | rst_hi, 0);
	mdelay(2);
	set_clr_bits(lane + 0x000, BIT(12), 0);
	mdelay(2);
	set_clr_bits(eth->serdes + 0x400, clk_keep | rst_lo, 0);
	mdelay(2);

	ret = readl_poll_timeout(lane + 0x094, v, v & BIT(23), 100, 20000);
	if (ret)
		dev_warn(eth->dev, "UNI-SerDes%u PLL unlock (0x%08x)\n",
			 xmac_id, v);
	ret = readl_poll_timeout(lane + 0x06c, v, (v & 0x5U) == 0x5U,
				 100, 20000);
	if (ret)
		dev_warn(eth->dev, "UNI-SerDes%u ready bits not set (0x%08x)\n",
			 xmac_id, v);
}

static void zx279132_xpcs_set_speed_duplex(void __iomem *xpcs,
					   int speed, int duplex)
{
	u32 spd_bits;

	switch (speed) {
	case SPEED_2500:
		spd_bits = 0x0020U;
		break;
	case SPEED_1000:
		spd_bits = 0x0040U;
		break;
	case SPEED_100:
		spd_bits = 0x2000U;
		break;
	case SPEED_10:
	default:
		spd_bits = 0x0000U;
		break;
	}

	set_clr_bits(xpcs + 0x7c0000, spd_bits, 0x2060U);
	if (duplex == DUPLEX_HALF)
		set_clr_bits(xpcs + 0x7c0000, 0, BIT(8));
	else
		set_clr_bits(xpcs + 0x7c0000, BIT(8), 0);
}

static int zx279132_xpcs_wait_idle(struct zx279132_eth *eth, u8 xmac_id)
{
	void __iomem *xpcs = ZX_XPCS_BASE(eth, xmac_id);
	u32 v;
	int ret;

	set_clr_bits(xpcs + 0x0c0000, BIT(11), 0);
	ret = readl_poll_timeout(xpcs + 0x0e0040, v,
				 ((v >> 2) & 0x7U) != 4U, 50, 20000);
	if (ret)
		dev_warn(eth->dev, "XPCS%u wait idle timeout (0x%08x)\n",
			 xmac_id, v);
	set_clr_bits(xpcs + 0x0c0000, 0, BIT(11));
	return ret;
}

static int zx279132_xmac_hw_config(struct zx279132_eth *eth, u8 xmac_id,
				   int sds_mode, int speed, int duplex,
				   bool enable_mac)
{
	void __iomem *xmac = eth->nppt + ZX_NPPT_XMAC_BASE(xmac_id);
	void __iomem *xpcs = ZX_XPCS_BASE(eth, xmac_id);
	u32 xmac_speed, v;
	bool hsgmii;

	mutex_lock(&eth->xmac_lock);

	set_clr_bits(xmac + 0x000, 0, BIT(0));
	set_clr_bits(xmac + 0x010, 0, BIT(0));

	/* xpcs_prepare_for_switch_mode() */
	set_clr_bits(xpcs + 0x7c0000, 0, BIT(12));
	set_clr_bits(xpcs + 0x7e0000, 0,
		     BIT(2) | BIT(3) | BIT(8) | BIT(9) | BIT(13));
	set_clr_bits(xpcs + 0x7e0004, 0,
		     BIT(0) | BIT(3) | BIT(4) | BIT(8));
	set_clr_bits(xpcs + 0x0e0000, 0,
		     BIT(2) | BIT(9) | BIT(10) | BIT(13));

	switch (sds_mode) {
	case ZX_RTL822X_SDS_SGMII:
		writel(0x01U, xpcs + 0x0c001c);
		set_clr_bits(xpcs + 0x0e0010, 0, BIT(0));
		set_clr_bits(xpcs + 0x040000, 0, BIT(13));
		set_clr_bits(xpcs + 0x0c0000, 0, BIT(13));
		zx279132_xpcs_set_speed_duplex(xpcs, speed, duplex);
		zx279132_xpcs_wait_idle(eth, xmac_id);
		set_clr_bits(xpcs + 0x7e0004, 2U << 1, 0x6U);
		/* Keep SGMII Clause-37 AN enabled */
		set_clr_bits(xpcs + 0x7c0000, 0, BIT(12));
		set_clr_bits(xpcs + 0x7e0004, BIT(0), BIT(4));
		set_clr_bits(xpcs + 0x7e0000, BIT(9), 0);
		set_clr_bits(xpcs + 0x7c0000, BIT(12), 0);
		if (speed == SPEED_100)
			xmac_speed = 4U;
		else if (speed == SPEED_10)
			xmac_speed = 7U;
		else
			xmac_speed = 3U;
		hsgmii = false;
		break;

	case ZX_RTL822X_SDS_HISGMII:
		writel(0x01U, xpcs + 0x0c001c);
		set_clr_bits(xpcs + 0x0e0010, 0, BIT(0));
		set_clr_bits(xpcs + 0x040000, 0, BIT(13));
		set_clr_bits(xpcs + 0x0c0000, 0, BIT(13));
		set_clr_bits(xpcs + 0x7e0000, BIT(2) | BIT(13), 0);
		set_clr_bits(xpcs + 0x0e0000, BIT(2) | BIT(13), 0);
		zx279132_xpcs_set_speed_duplex(xpcs, SPEED_1000, DUPLEX_FULL);
		zx279132_xpcs_wait_idle(eth, xmac_id);
		set_clr_bits(xpcs + 0x7e0004, 2U << 1, 0x6U);
		set_clr_bits(xpcs + 0x7c0000, 0, BIT(12));
		set_clr_bits(xpcs + 0x7e0004, BIT(0), BIT(4));
		set_clr_bits(xpcs + 0x7e0000, BIT(9), 0);
		writel(0x7a1U, xpcs + 0x7e0028);
		set_clr_bits(xpcs + 0x7e0000, BIT(3), 0);
		set_clr_bits(xpcs + 0x7c0000, BIT(12), 0);
		xmac_speed = 2U;
		hsgmii = true;
		break;

	case ZX_RTL822X_SDS_2500BASEX:
	default:
		writel(0x0eU, xpcs + 0x0c001c);
		set_clr_bits(xpcs + 0x040000, 0, BIT(13));
		set_clr_bits(xpcs + 0x040000, BIT(11), 0);
		udelay(20);
		set_clr_bits(xpcs + 0x040000, 0, BIT(11));
		xmac_speed = 6U;
		hsgmii = true;
		break;
	}

	writel(0x00010000U | (xmac_speed << 29), xmac + 0x000);
	if (duplex == DUPLEX_HALF)
		set_clr_bits(xmac + 0x500, BIT(24), 0);
	else
		set_clr_bits(xmac + 0x500, 0, BIT(24));
	writel(0x3e800086U, xmac + 0x010);
	writel(0x80000001U, xmac + 0x020);
	writel(0x00000002U, xmac + 0x280);
	set_clr_bits(xmac + 0x3400, 0x200U, 0);

	zx279132_uni_serdes_program(eth, xmac_id, hsgmii);

	if (duplex == DUPLEX_HALF)
		set_clr_bits(eth->nppt + NPPT_SOPC_HALF_MODE,
			     ZX_NPPT_SOPC_HALF_XMAC(xmac_id), 0);
	else
		set_clr_bits(eth->nppt + NPPT_SOPC_HALF_MODE, 0,
			     ZX_NPPT_SOPC_HALF_XMAC(xmac_id));

	readl_poll_timeout(eth->nppt + ZX_NPPT_SOPC_XMAC_ACK_ST(xmac_id), v,
			   v & 1U, 50, 10000);
	nppt_w(eth, ZX_NPPT_SOPC_XMAC_SEND_EN(xmac_id), 1U);

	if (enable_mac) {
		set_clr_bits(xmac + 0x010, BIT(0), 0);
		set_clr_bits(xmac + 0x000, BIT(0), 0);
	}

	mutex_unlock(&eth->xmac_lock);
	return 0;
}

static int zx279132_xmac_init(struct zx279132_eth *eth, u8 xmac_id)
{
	void __iomem *xpcs = ZX_XPCS_BASE(eth, xmac_id);
	u32 v;
	int ret;

	/* Configure uni4 (xmac0) or uni5 (xmac1) mode bits */
	set_clr_bits(eth->nppt + 0x0024U + (u32)xmac_id * 4U, 0, ~0xfc7fffffU);

	/* xpcs_init(xmac_id) & xmac_reset(xmac_id) */
	ret = readl_poll_timeout(xpcs + 0x0c0000, v, !(v & BIT(15)),
				 20, 20000);
	if (ret)
		return ret;
	ret = readl_poll_timeout(xpcs + 0x7c0000, v, !(v & BIT(15)),
				 20, 20000);
	if (ret)
		return ret;
	set_clr_bits(xpcs + 0x7e0004, 0, BIT(3) | BIT(8));
	zx279132_mac_reset_bits(eth, ZX_NPPT_RST_XMAC(xmac_id));

	return zx279132_xmac_hw_config(eth, xmac_id, ZX_RTL822X_SDS_2500BASEX,
				       SPEED_2500, DUPLEX_FULL, false);
}

/* ---------- SSP0 PIO & Chip_201 Companion 2.5G Mux (ZX279133) ---------- */

#define ZX_SSP_COM_CTRL		0x04U
#define ZX_SSP_FMT_CTRL		0x08U
#define ZX_SSP_DR		0x0cU
#define ZX_SSP_FIFO_CTRL	0x10U
#define ZX_SSP_FIFO_SR		0x14U

#define CHIP201_XMAC_REG(id, off)	((((u32)(id) + 7U) << 16) + ((off) >> 2))
#define CHIP201_XPCS_REG(id, off)	(((u32)(id) << 23) + (off))
#define CHIP201_SERDES201_BASE		0x070000U
#define CHIP201_SERDES051_BASE		0x080000U
#define CHIP201_PCS_LINK_REG		0x0b0021U

static const u32 zx279133_serdes_10gbase_r_regs[49] = {
	0xe0000004U, 0x50a840a3U, 0x013e8687U, 0x0210c073U,
	0x00000048U, 0x00000000U, 0x00ff8000U, 0x00238020U,
	0x80000400U, 0x00020000U, 0x0c633830U, 0x00000e46U,
	0x00000020U, 0x00002000U, 0x00000000U, 0x00ff0000U,
	0x05a85100U, 0x00000000U, 0x4f042b2aU, 0x60002200U,
	0x34000003U, 0x00000100U, 0x00000080U, 0x00000000U,
	0x200554a8U, 0x67748091U, 0x01000000U, 0x40003b00U,
	0xa9004000U, 0x10670002U, 0x000000daU, 0xf20000c8U,
	0x10371037U, 0x01000200U, 0x00020001U, 0x10000000U,
	0x00084008U, 0x802dc000U, 0x000000ffU, 0x55555500U,
	0x55555555U, 0x00555555U, 0x30000818U, 0x40002000U,
	0x0000000cU, 0x01000000U, 0x00000080U, 0x00010000U,
	0x00000000U,
};

static const u32 chip201_serdes051_2p5g_x_regs[49] = {
	0x00000004U, 0x000040a0U, 0x00008009U, 0x1f500000U,
	0x00000004U, 0x00194000U, 0x00000000U, 0x00000220U,
	0x80000000U, 0x00000000U, 0x00000010U, 0x00000421U,
	0x00000000U, 0x00000000U, 0x00000000U, 0x00000000U,
	0x04a85100U, 0x00000000U, 0x04040b2aU, 0x80002200U,
	0x00000604U, 0x00000100U, 0x00000080U, 0x00000000U,
	0x200554a8U, 0x3de49092U, 0x01000000U, 0xc0003700U,
	0xa9004000U, 0x10108000U, 0x000000daU, 0xf20000c8U,
	0x10371037U, 0x01000200U, 0x00020001U, 0x10000000U,
	0x00002000U, 0x00000000U, 0x000000ffU, 0x33333300U,
	0x33333333U, 0x00333333U, 0x20000818U, 0x0000201cU,
	0x0000000cU, 0x01000000U, 0x00000080U, 0x00010000U,
	0x00000000U,
};

static int zx279133_ssp0_xfer4(struct zx279132_eth *eth, const u8 tx[4],
			       u8 rx[4])
{
	u32 v, rx_cnt = 0;
	int i, ret;

	ret = readl_poll_timeout_atomic(eth->ssp0 + ZX_SSP_COM_CTRL, v,
					!(v & BIT(4)), 1, 2000);
	if (ret)
		return ret;

	/* Drain any stale RX FIFO bytes before loading next 4-byte transfer */
	for (i = 0; i < 32; i++) {
		if (!((readl(eth->ssp0 + ZX_SSP_FIFO_SR) >> 5) & 0x1fU))
			break;
		(void)readb(eth->ssp0 + ZX_SSP_DR);
	}

	/* 8-bit, SPI mode 1 (CPHA=1, CPOL=0), CS0 TX/RX enabled */
	writel(0x78U, eth->ssp0 + ZX_SSP_FMT_CTRL);
	writel(0x0770U, eth->ssp0 + ZX_SSP_FIFO_CTRL);

	/* zx_spi requires TX bytes even on reads to drive SCLK */
	for (i = 0; i < 4; i++)
		writeb(tx ? tx[i] : 0U, eth->ssp0 + ZX_SSP_DR);

	writel(0x02U, eth->ssp0 + ZX_SSP_COM_CTRL);

	for (i = 0; i < 2000 && rx_cnt < 4U; i++) {
		if ((readl(eth->ssp0 + ZX_SSP_FIFO_SR) >> 5) & 0x1fU) {
			u8 b = readb(eth->ssp0 + ZX_SSP_DR);

			if (rx)
				rx[rx_cnt] = b;
			rx_cnt++;
		} else {
			udelay(1);
		}
	}
	if (rx_cnt < 4U) {
		writel(0U, eth->ssp0 + ZX_SSP_COM_CTRL);
		return -ETIMEDOUT;
	}

	ret = readl_poll_timeout_atomic(eth->ssp0 + ZX_SSP_FIFO_SR, v,
					!(v & BIT(4)), 1, 2000);
	if (!ret)
		ret = readl_poll_timeout_atomic(eth->ssp0 + ZX_SSP_COM_CTRL, v,
						v & BIT(4), 1, 2000);
	writel(0U, eth->ssp0 + ZX_SSP_COM_CTRL);
	if (!ret)
		ret = readl_poll_timeout_atomic(eth->ssp0 + ZX_SSP_COM_CTRL, v,
						!(v & BIT(4)), 1, 2000);
	return ret;
}

static void zx279133_chip201_encode_cmd(u32 addr, bool is_write, u8 cmd[4])
{
	addr &= 0x1ffffffU;
	cmd[0] = (addr >> 17) & 0xffU;
	cmd[1] = (addr >> 9) & 0xffU;
	cmd[2] = (addr >> 1) & 0xffU;
	cmd[3] = ((addr & 1U) << 7) | (is_write ? 0x40U : 0x00U);
}

static int zx279133_chip201_read(struct zx279132_eth *eth, u32 addr, u32 *val)
{
	u8 cmd[4], rx[4] = { 0 };
	int ret;

	zx279133_chip201_encode_cmd(addr, false, cmd);

	mutex_lock(&eth->spi_lock);
	ret = zx279133_ssp0_xfer4(eth, cmd, NULL);
	if (!ret)
		ret = zx279133_ssp0_xfer4(eth, NULL, rx);
	mutex_unlock(&eth->spi_lock);

	if (!ret)
		*val = get_unaligned_be32(rx);
	return ret;
}

static int zx279133_chip201_write(struct zx279132_eth *eth, u32 addr, u32 val)
{
	u8 cmd[4], data[4];
	int ret;

	zx279133_chip201_encode_cmd(addr, true, cmd);
	put_unaligned_be32(val, data);

	mutex_lock(&eth->spi_lock);
	ret = zx279133_ssp0_xfer4(eth, cmd, NULL);
	if (!ret)
		ret = zx279133_ssp0_xfer4(eth, data, NULL);
	mutex_unlock(&eth->spi_lock);

	return ret;
}

static int zx279133_chip201_modify(struct zx279132_eth *eth, u32 addr,
				   u32 set, u32 clr)
{
	u32 val = 0;
	int ret;

	ret = zx279133_chip201_read(eth, addr, &val);
	if (ret)
		return ret;

	val = (val & ~clr) | set;
	return zx279133_chip201_write(eth, addr, val);
}

static int zx279133_chip201_poll_reg(struct zx279132_eth *eth, u32 addr,
				     u32 mask, u32 match, u32 timeout_ms)
{
	unsigned long deadline = jiffies + msecs_to_jiffies(timeout_ms);
	u32 val = 0;
	int ret;

	do {
		ret = zx279133_chip201_read(eth, addr, &val);
		if (ret)
			return ret;
		if ((val & mask) == match)
			return 0;
		usleep_range(50, 100);
	} while (time_before(jiffies, deadline));

	return -ETIMEDOUT;
}

static int zx279133_chip201_serdes201_init(struct zx279132_eth *eth)
{
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(zx279133_serdes_10gbase_r_regs); i++) {
		u32 val = zx279133_serdes_10gbase_r_regs[i];

		if (i == 6)
			val = 0x0b016000U;
		ret = zx279133_chip201_write(eth,
					     CHIP201_SERDES201_BASE + i * 4U,
					     val);
		if (ret)
			return ret;
	}

	ret = zx279133_chip201_modify(eth, CHIP201_SERDES201_BASE + 0x54U,
				      BIT(0), 0);
	if (ret)
		return ret;

	ret = zx279133_chip201_poll_reg(eth, CHIP201_SERDES201_BASE + 0xd0U,
					BIT(0), BIT(0), 50);
	if (ret)
		dev_warn(eth->dev, "Chip_201 SerDes_201 PLL lock timeout\n");

	ret = zx279133_chip201_poll_reg(eth, CHIP201_SERDES201_BASE + 0xe4U,
					BIT(1), BIT(1), 50);
	if (ret)
		dev_warn(eth->dev, "Chip_201 SerDes_201 ready timeout\n");

	mdelay(2);
	return 0;
}

static int zx279133_chip201_serdes051_init(struct zx279132_eth *eth,
					   bool is_2p5g)
{
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(chip201_serdes051_2p5g_x_regs); i++) {
		u32 val = chip201_serdes051_2p5g_x_regs[i];

		if (!is_2p5g) {
			switch (i) {
			case 1:
				val = 0x0000c0a0U;
				break;
			case 2:
				val = 0x00008007U;
				break;
			case 3:
				val = 0x19100000U;
				break;
			case 5:
				val = 0x00190000U;
				break;
			case 7:
				val = 0x00000420U;
				break;
			case 18:
				val = 0x01040b2aU;
				break;
			case 19:
				val = 0x62002200U;
				break;
			case 20:
				val = 0x00000001U;
				break;
			default:
				break;
			}
		}

		ret = zx279133_chip201_write(eth,
					     CHIP201_SERDES051_BASE + i * 4U,
					     val);
		if (ret)
			return ret;
	}

	ret = zx279133_chip201_modify(eth, CHIP201_SERDES051_BASE + 0x54U,
				      BIT(0), 0);
	if (ret)
		return ret;

	if (is_2p5g)
		ret = zx279133_chip201_poll_reg(eth,
						CHIP201_SERDES051_BASE + 0xccU,
						0x7U, 0x7U, 50);
	else
		ret = zx279133_chip201_poll_reg(eth,
						CHIP201_SERDES051_BASE + 0xccU,
						BIT(1), BIT(1), 50);
	if (ret)
		dev_warn(eth->dev,
			 "Chip_201 SerDes_051 PLL lock timeout (2p5g=%u)\n",
			 is_2p5g);

	ret = zx279133_chip201_poll_reg(eth, CHIP201_SERDES051_BASE + 0xe4U,
					BIT(1), BIT(1), 50);
	if (ret)
		dev_warn(eth->dev,
			 "Chip_201 SerDes_051 ready timeout (2p5g=%u)\n",
			 is_2p5g);

	mdelay(2);
	return 0;
}

static int zx279133_chip201_trunk_init(struct zx279132_eth *eth)
{
	void __iomem *xmac0 = eth->nppt + ZX_NPPT_XMAC_BASE(0);
	void __iomem *xpcs0 = ZX_XPCS_BASE(eth, 0);
	u32 v = 0, soc_pcs = 0, c201_pcs = 0;
	int i, ret;

	/* 1. SoC XMAC0 + XPCS0 + Uni-SerDes0 (10GBASE-R innerport) */
	set_clr_bits(eth->nppt + 0x0024U, 0, ~0xfc7fffffU);

	if ((readl(eth->topcrm + 0x70) & (BIT(4) | BIT(5))) != (BIT(4) | BIT(5))) {
		set_clr_bits(eth->topcrm + 0x70, BIT(4) | BIT(5), 0);
		mdelay(2);
	}

	ret = readl_poll_timeout(xpcs0 + 0x0c0000, v, !(v & BIT(15)),
				 20, 20000);
	if (ret)
		return ret;
	ret = readl_poll_timeout(xpcs0 + 0x7c0000, v, !(v & BIT(15)),
				 20, 20000);
	if (ret)
		return ret;
	set_clr_bits(xpcs0 + 0x7e0004, 0, BIT(3) | BIT(8));
	zx279132_mac_reset_bits(eth, ZX_NPPT_RST_XMAC(0));

	set_clr_bits(xmac0 + 0x010, 0, BIT(0));
	set_clr_bits(xmac0 + 0x000, 0, BIT(0));

	set_clr_bits(eth->topcrm + 0x70, 0, BIT(4) | BIT(5));
	mdelay(2);
	set_clr_bits(eth->topcrm + 0x70, BIT(4) | BIT(5), 0);
	mdelay(2);

	for (i = 0; i < ARRAY_SIZE(zx279133_serdes_10gbase_r_regs); i++)
		writel(zx279133_serdes_10gbase_r_regs[i],
		       eth->serdes + i * 4U);
	set_clr_bits(eth->serdes + 0x54, BIT(0), 0);
	ret = readl_poll_timeout(eth->serdes + 0xd0, v, v & BIT(0), 50, 20000);
	if (ret)
		dev_warn(eth->dev, "ZX279133 Uni-SerDes0 PLL unlock (0x%08x)\n",
			 v);
	ret = readl_poll_timeout(eth->serdes + 0xe4, v, v & BIT(1), 50, 20000);
	if (ret)
		dev_warn(eth->dev, "ZX279133 Uni-SerDes0 ready timeout (0x%08x)\n",
			 v);
	mdelay(2);

	set_clr_bits(xpcs0 + 0x7c0000, 0, BIT(12));
	set_clr_bits(xpcs0 + 0x7e0000, 0,
		     BIT(2) | BIT(3) | BIT(8) | BIT(9) | BIT(13));
	set_clr_bits(xpcs0 + 0x7e0004, 0, BIT(0) | BIT(3) | BIT(4) | BIT(8));
	set_clr_bits(xpcs0 + 0x0e0000, 0, BIT(2) | BIT(9) | BIT(10) | BIT(13));
	writel(0x00U, xpcs0 + 0x0c001c);
	set_clr_bits(xpcs0 + 0x0c0000, BIT(11), 0);
	udelay(200);
	set_clr_bits(xpcs0 + 0x0c0000, 0, BIT(11));
	set_clr_bits(xpcs0 + 0x0e0014, BIT(4), 0); /* byPassEnableSet(0, 1) */

	writel(0x00010000U, xmac0 + 0x000);
	set_clr_bits(xmac0 + 0x500, 0, BIT(24));
	writel(0x3e8000c6U, xmac0 + 0x010);
	writel(0x80000001U, xmac0 + 0x020);
	writel(0x00000002U, xmac0 + 0x280);
	set_clr_bits(xmac0 + 0x3400, 0x200U, 0);
	set_clr_bits(eth->nppt + NPPT_SOPC_HALF_MODE, 0,
		     ZX_NPPT_SOPC_HALF_XMAC(0));
	readl_poll_timeout(eth->nppt + ZX_NPPT_SOPC_XMAC_ACK_ST(0), v,
			   v & 1U, 50, 10000);
	nppt_w(eth, ZX_NPPT_SOPC_XMAC_SEND_EN(0), 1U);

	/* 2. Chip_201 XMAC2 + XPCS2 + Uni-SerDes_201 (10GBASE-R) */
	ret = zx279133_chip201_modify(eth, CHIP201_XMAC_REG(2, 0x010),
				      0, BIT(0));
	if (ret)
		return ret;
	ret = zx279133_chip201_modify(eth, CHIP201_XMAC_REG(2, 0x000),
				      0, BIT(0));
	if (ret)
		return ret;

	ret = zx279133_chip201_poll_reg(eth, CHIP201_XPCS_REG(2, 0x0c0000),
					BIT(15), 0, 20);
	if (ret)
		return ret;
	ret = zx279133_chip201_poll_reg(eth, CHIP201_XPCS_REG(2, 0x7c0000),
					BIT(15), 0, 20);
	if (ret)
		return ret;
	ret = zx279133_chip201_modify(eth, CHIP201_XPCS_REG(2, 0x7e0004),
				      0, BIT(3) | BIT(8));
	if (ret)
		return ret;

	ret = zx279133_chip201_serdes201_init(eth);
	if (ret)
		return ret;

	ret = zx279133_chip201_modify(eth, CHIP201_XPCS_REG(2, 0x7c0000),
				      0, BIT(12));
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XPCS_REG(2, 0x7e0000),
					     0, BIT(2) | BIT(3) | BIT(8) |
					     BIT(9) | BIT(13));
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XPCS_REG(2, 0x7e0004),
					     0, BIT(0) | BIT(3) | BIT(4) |
					     BIT(8));
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XPCS_REG(2, 0x0e0000),
					     0, BIT(2) | BIT(9) | BIT(10) |
					     BIT(13));
	ret = ret ?: zx279133_chip201_write(eth, CHIP201_XPCS_REG(2, 0x0c001c),
					    0x00U);
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XPCS_REG(2, 0x0c0000),
					     BIT(11), 0);
	if (ret)
		return ret;
	udelay(200);
	ret = zx279133_chip201_modify(eth, CHIP201_XPCS_REG(2, 0x0c0000),
				      0, BIT(11));
	if (ret)
		return ret;

	ret = zx279133_chip201_write(eth, CHIP201_XMAC_REG(2, 0x000),
				     0x00010000U);
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XMAC_REG(2, 0x500),
					     0, BIT(24));
	ret = ret ?: zx279133_chip201_write(eth, CHIP201_XMAC_REG(2, 0x010),
					    0x3e8000c6U);
	ret = ret ?: zx279133_chip201_write(eth, CHIP201_XMAC_REG(2, 0x020),
					    0x80000001U);
	ret = ret ?: zx279133_chip201_write(eth, CHIP201_XMAC_REG(2, 0x280),
					    0x00000002U);
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XMAC_REG(2, 0x3400),
					     0x200U, 0);
	if (ret)
		return ret;

	/* 3. Power-up both 10G SerDes lanes and enable XMAC0 & XMAC2 TX/RX */
	set_clr_bits(eth->serdes + 0x54, BIT(0), 0);
	mdelay(5);
	ret = zx279133_chip201_modify(eth, CHIP201_SERDES201_BASE + 0x54U,
				      BIT(0), 0);
	if (ret)
		return ret;
	mdelay(5);

	set_clr_bits(xmac0 + 0x010, BIT(0), 0);
	set_clr_bits(xmac0 + 0x000, BIT(0), 0);
	ret = zx279133_chip201_modify(eth, CHIP201_XMAC_REG(2, 0x010),
				      BIT(0), 0);
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XMAC_REG(2, 0x000),
					     BIT(0), 0);
	if (ret)
		return ret;

	for (i = 0; i < 20; i++) {
		soc_pcs = nppt_r(eth, 0x0084) & BIT(0);
		if (!zx279133_chip201_read(eth, CHIP201_PCS_LINK_REG, &c201_pcs) &&
		    soc_pcs && (c201_pcs & BIT(0)))
			break;
		msleep(5);
	}

	dev_info(eth->dev,
		 "Chip_201 10GBASE-R inner trunk: soc_pcs=0x%x chip201_pcs=0x%08x\n",
		 nppt_r(eth, 0x0084), c201_pcs);
	return 0;
}

static int zx279133_chip201_xmac3_config(struct zx279132_eth *eth,
					 int sds_mode, int speed, int duplex,
					 bool enable_mac)
{
	bool is_2p5g = (sds_mode != ZX_RTL822X_SDS_SGMII);
	u32 xmac_speed, spd_bits;
	int ret;

	mutex_lock(&eth->xmac_lock);

	ret = zx279133_chip201_modify(eth, CHIP201_XMAC_REG(3, 0x010),
				      0, BIT(0));
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XMAC_REG(3, 0x000),
					     0, BIT(0));
	if (ret)
		goto out_unlock;

	ret = zx279133_chip201_serdes051_init(eth, is_2p5g);
	if (ret)
		goto out_unlock;

	ret = zx279133_chip201_modify(eth, CHIP201_XPCS_REG(3, 0x7c0000),
				      0, BIT(12));
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XPCS_REG(3, 0x7e0000),
					     0, BIT(2) | BIT(3) | BIT(8) |
					     BIT(9) | BIT(13));
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XPCS_REG(3, 0x7e0004),
					     0, BIT(0) | BIT(3) | BIT(4) |
					     BIT(8));
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XPCS_REG(3, 0x0e0000),
					     0, BIT(2) | BIT(9) | BIT(10) |
					     BIT(13));
	if (ret)
		goto out_unlock;

	if (is_2p5g) {
		ret = zx279133_chip201_write(eth, CHIP201_XPCS_REG(3, 0x0c001c),
					     0x0eU);
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x040000),
						     0, BIT(13));
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x040000),
						     BIT(11), 0);
		if (ret)
			goto out_unlock;
		udelay(200);
		ret = zx279133_chip201_modify(eth, CHIP201_XPCS_REG(3, 0x040000),
					      0, BIT(11));
		xmac_speed = 6U;
	} else {
		switch (speed) {
		case SPEED_100:
			spd_bits = 0x2000U;
			xmac_speed = 4U;
			break;
		case SPEED_10:
			spd_bits = 0x0000U;
			xmac_speed = 7U;
			break;
		case SPEED_1000:
		default:
			spd_bits = 0x0040U;
			xmac_speed = 3U;
			break;
		}
		if (duplex != DUPLEX_HALF)
			spd_bits |= BIT(8);

		ret = zx279133_chip201_write(eth, CHIP201_XPCS_REG(3, 0x0c001c),
					     0x01U);
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x0e0010),
						     0, BIT(0));
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x040000),
						     0, BIT(13));
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x0c0000),
						     0, BIT(13));
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x7c0000),
						     spd_bits, 0x2060U | BIT(8));
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x0c0000),
						     BIT(11), 0);
		if (ret)
			goto out_unlock;

		(void)zx279133_chip201_poll_reg(eth,
						CHIP201_XPCS_REG(3, 0x0e0040),
						0x7U << 2, 0x0U, 20);
		ret = zx279133_chip201_modify(eth, CHIP201_XPCS_REG(3, 0x0c0000),
					      0, BIT(11));
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x7e0004),
						     2U << 1, 0x6U);
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x7c0000),
						     0, BIT(12));
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x7e0004),
						     BIT(0), BIT(4));
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x7e0000),
						     BIT(9), 0);
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x7c0000),
						     BIT(12), 0);
	}
	if (ret)
		goto out_unlock;

	ret = zx279133_chip201_write(eth, CHIP201_XMAC_REG(3, 0x000),
				     0x00010000U | (xmac_speed << 29));
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XMAC_REG(3, 0x500),
					     duplex == DUPLEX_HALF ? BIT(24) : 0,
					     duplex == DUPLEX_HALF ? 0 : BIT(24));
	ret = ret ?: zx279133_chip201_write(eth, CHIP201_XMAC_REG(3, 0x010),
					    0x3e8000c6U);
	ret = ret ?: zx279133_chip201_write(eth, CHIP201_XMAC_REG(3, 0x020),
					    0x80000001U);
	ret = ret ?: zx279133_chip201_write(eth, CHIP201_XMAC_REG(3, 0x280),
					    0x00000002U);
	ret = ret ?: zx279133_chip201_modify(eth, CHIP201_XMAC_REG(3, 0x3400),
					     0x200U, 0);
	if (ret)
		goto out_unlock;

	if (enable_mac) {
		ret = zx279133_chip201_modify(eth, CHIP201_XMAC_REG(3, 0x010),
					      BIT(0), 0);
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XMAC_REG(3, 0x000),
						     BIT(0), 0);
	}

out_unlock:
	mutex_unlock(&eth->xmac_lock);
	return ret;
}

static void zx279133_chip201_xmac3_sync_sgmii(struct zx279132_eth *eth,
					      int speed)
{
	u32 an_sts = 0, xmac_speed;

	mutex_lock(&eth->xmac_lock);
	if (!zx279133_chip201_read(eth, CHIP201_XPCS_REG(3, 0x7e0008),
				   &an_sts) && (an_sts & BIT(0)))
		zx279133_chip201_write(eth, CHIP201_XPCS_REG(3, 0x7e0008),
				       an_sts & ~BIT(0));

	if (speed == SPEED_100)
		xmac_speed = 4U;
	else if (speed == SPEED_10)
		xmac_speed = 7U;
	else
		xmac_speed = 3U;

	zx279133_chip201_modify(eth, CHIP201_XMAC_REG(3, 0x000),
				xmac_speed << 29, 0xe0000000U);
	mutex_unlock(&eth->xmac_lock);
}

static int zx279133_chip201_gpio_get_direction(struct gpio_chip *gc,
					       unsigned int offset)
{
	struct zx279132_eth *eth = gpiochip_get_data(gc);
	u32 val = 0;
	int ret;

	if (offset >= 8)
		return -EINVAL;

	ret = zx279133_chip201_read(eth, 0x000038U, &val);
	if (ret)
		return ret;

	return (val & BIT(16U + offset)) ? GPIO_LINE_DIRECTION_IN :
					   GPIO_LINE_DIRECTION_OUT;
}

static int zx279133_chip201_gpio_direction_input(struct gpio_chip *gc,
						 unsigned int offset)
{
	struct zx279132_eth *eth = gpiochip_get_data(gc);

	if (offset >= 8)
		return -EINVAL;

	return zx279133_chip201_modify(eth, 0x000038U, BIT(16U + offset), 0);
}

static int zx279133_chip201_gpio_direction_output(struct gpio_chip *gc,
						  unsigned int offset,
						  int value)
{
	struct zx279132_eth *eth = gpiochip_get_data(gc);
	u32 set, clr;

	if (offset >= 8)
		return -EINVAL;

	set = value ? BIT(offset) : 0U;
	clr = BIT(16U + offset) | (value ? 0U : BIT(offset));
	return zx279133_chip201_modify(eth, 0x000038U, set, clr);
}

static int zx279133_chip201_gpio_get(struct gpio_chip *gc, unsigned int offset)
{
	struct zx279132_eth *eth = gpiochip_get_data(gc);
	u32 val = 0;
	int ret;

	if (offset >= 8)
		return -EINVAL;

	ret = zx279133_chip201_read(eth, 0x000038U, &val);
	if (ret)
		return ret;

	if (val & BIT(16U + offset))
		return !!(val & BIT(8U + offset));

	return !!(val & BIT(offset));
}

static int zx279133_chip201_gpio_set(struct gpio_chip *gc, unsigned int offset,
				     int value)
{
	struct zx279132_eth *eth = gpiochip_get_data(gc);

	if (offset >= 8)
		return -EINVAL;

	return zx279133_chip201_modify(eth, 0x000038U,
				       value ? BIT(offset) : 0U,
				       value ? 0U : BIT(offset));
}

static int zx279133_chip201_gpio_register(struct zx279132_eth *eth)
{
	struct device_node *gc_np;
	int ret;

	gc_np = of_get_child_by_name(eth->dev->of_node, "gpio-controller");
	if (!gc_np)
		return 0;

	eth->chip201_gc.label = "zx279133-chip201-gpio";
	eth->chip201_gc.parent = eth->dev;
	eth->chip201_gc.owner = THIS_MODULE;
	eth->chip201_gc.fwnode = of_fwnode_handle(gc_np);
	eth->chip201_gc.base = -1;
	eth->chip201_gc.ngpio = 8;
	eth->chip201_gc.can_sleep = true;
	eth->chip201_gc.get_direction = zx279133_chip201_gpio_get_direction;
	eth->chip201_gc.direction_input = zx279133_chip201_gpio_direction_input;
	eth->chip201_gc.direction_output = zx279133_chip201_gpio_direction_output;
	eth->chip201_gc.get = zx279133_chip201_gpio_get;
	eth->chip201_gc.set = zx279133_chip201_gpio_set;

	ret = devm_gpiochip_add_data(eth->dev, &eth->chip201_gc, eth);
	of_node_put(gc_np);
	if (ret)
		dev_err(eth->dev,
			"failed to register Chip_201 GPIO controller: %d\n",
			ret);
	return ret;
}

static bool zx279133_dt_has_miniolt_port(struct zx279132_eth *eth)
{
	struct device_node *ports_np, *child;
	bool found = false;

	ports_np = of_get_child_by_name(eth->dev->of_node, "ports");
	if (!ports_np)
		return false;

	for_each_available_child_of_node(ports_np, child) {
		if (of_property_present(child, "zte,miniolt-tpid")) {
			found = true;
			of_node_put(child);
			break;
		}
	}
	of_node_put(ports_np);
	return found;
}

static int zx279133_chip201_probe_sig(struct zx279132_eth *eth,
				      u32 *chiptype, u32 *xpcs2_id,
				      unsigned int tries,
				      unsigned int delay_ms)
{
	u32 dummy = 0;
	unsigned int i;
	int ret;

	/* Dummy read to synchronize SPI slave frame state */
	(void)zx279133_chip201_read(eth, 0x000038U, &dummy);

	for (i = 0; i < tries; i++) {
		ret = zx279133_chip201_read(eth, 0x00004cU, chiptype);
		if (!ret)
			ret = zx279133_chip201_read(eth,
						    CHIP201_XPCS_REG(2, 0x0c0004),
						    xpcs2_id);
		if (!ret &&
		    !(*chiptype == 0U && *xpcs2_id == 0U) &&
		    !(*chiptype == 0xffffffffU && *xpcs2_id == 0xffffffffU))
			return 0;
		if (i + 1 < tries)
			msleep(delay_ms);
	}

	return ret ?: -ENODEV;
}

static int zx279133_chip201_init(struct zx279132_eth *eth)
{
	u32 chiptype = 0, xpcs2_id = 0;
	int ret;

	/* Probe active U-Boot Chip_201 first to avoid glitching POWER_VCC3V3_CTRL */
	ret = zx279133_chip201_probe_sig(eth, &chiptype, &xpcs2_id, 5, 10);
	if (ret && eth->chip201_reset) {
		dev_info(eth->dev,
			 "Chip_201 not ready (reg4c=0x%08x xpcs2_id=0x%08x), pulsing reset\n",
			 chiptype, xpcs2_id);
		gpiod_set_value_cansleep(eth->chip201_reset, 1);
		msleep(30);
		gpiod_set_value_cansleep(eth->chip201_reset, 0);
		msleep(100);
		ret = zx279133_chip201_probe_sig(eth, &chiptype, &xpcs2_id, 25,
						 20);
	}

	dev_info(eth->dev, "Chip_201 probed via SSP0: reg4c=0x%08x xpcs2_id=0x%08x\n",
		 chiptype, xpcs2_id);

	if (ret) {
		dev_err(eth->dev, "Chip_201 invalid SPI signature\n");
		return ret;
	}

	eth->has_chip201 = true;

	/* OEM board_table [182]: Chip_201 GPIO 0 = POWER_VCC3V3_CTRL (out, low=ON) */
	(void)zx279133_chip201_modify(eth, 0x000038U, 0, BIT(16) | BIT(0));

	if (zx279133_dt_has_miniolt_port(eth)) {
		ret = zx279133_chip201_trunk_init(eth);
		if (ret) {
			dev_err(eth->dev, "Chip_201 10G trunk init failed: %d\n", ret);
			return ret;
		}

		ret = zx279133_chip201_poll_reg(eth, CHIP201_XPCS_REG(3, 0x0c0000),
						BIT(15), 0, 20);
		ret = ret ?: zx279133_chip201_poll_reg(eth,
						       CHIP201_XPCS_REG(3, 0x7c0000),
						       BIT(15), 0, 20);
		ret = ret ?: zx279133_chip201_modify(eth,
						     CHIP201_XPCS_REG(3, 0x7e0004),
						     0, BIT(3) | BIT(8));
		if (ret) {
			dev_err(eth->dev, "Chip_201 XMAC3 XPCS init failed: %d\n", ret);
			return ret;
		}

		ret = zx279133_chip201_xmac3_config(eth, ZX_RTL822X_SDS_2500BASEX,
						    SPEED_2500, DUPLEX_FULL, false);
		if (ret)
			return ret;
	}

	return zx279133_chip201_gpio_register(eth);
}

static void zx279132_xmac_sync_sgmii_an(struct zx279132_eth *eth, u8 xmac_id,
					int speed)
{
	void __iomem *xmac = eth->nppt + ZX_NPPT_XMAC_BASE(xmac_id);
	void __iomem *xpcs = ZX_XPCS_BASE(eth, xmac_id);
	u32 an_sts, xmac_speed;

	mutex_lock(&eth->xmac_lock);
	an_sts = readl(xpcs + 0x7e0008);
	if (an_sts & BIT(0))
		writel(an_sts & ~BIT(0), xpcs + 0x7e0008);

	if (speed == SPEED_100)
		xmac_speed = 4U;
	else if (speed == SPEED_10)
		xmac_speed = 7U;
	else
		xmac_speed = 3U;

	set_clr_bits(xmac + 0x000, xmac_speed << 29, 0xe0000000U);
	mutex_unlock(&eth->xmac_lock);
}

static void zx279132_rtl822x_serdes_setup(struct phy_device *phydev,
					  bool arm_loopback)
{
	int i, val;

	phy_clear_bits_mmd(phydev, MDIO_MMD_VEND1, 0x75f3, BIT(0));
	/* option=0: auto-switch between 2500BASE-X/HiSGMII and SGMII */
	phy_modify_mmd(phydev, MDIO_MMD_VEND1, 0x697a, 0x003f, 0x0000);
	phydev->rate_matching = RATE_MATCH_NONE;
	__set_bit(PHY_INTERFACE_MODE_2500BASEX, phydev->possible_interfaces);
	__set_bit(PHY_INTERFACE_MODE_SGMII, phydev->possible_interfaces);

	/* Vendor phy_rlt8226_serdes_setting_flow() loopback arming handshake */
	if (arm_loopback) {
		phy_set_bits_mmd(phydev, MDIO_MMD_VEND2, 0xa400, BIT(14));
		for (i = 0; i < 50; i++) {
			usleep_range(9000, 11000);
			val = phy_read_mmd(phydev, MDIO_MMD_VEND2, 0xa434);
			if (val >= 0 && (val & BIT(2)))
				break;
		}
		phy_clear_bits_mmd(phydev, MDIO_MMD_VEND2, 0xa400, BIT(14));
	}
	phy_modify_mmd(phydev, MDIO_MMD_VEND1, 0x75b5, 0x0007, 0x0008);
}

static int zx279132_rtl822x_init(struct phy_device *phydev)
{
	zx279132_rtl822x_serdes_setup(phydev, true);

	/* Configure LED0 for 10/100/1000/2500 link + RX/TX activity */
	phy_modify_mmd(phydev, MDIO_MMD_VEND2, 0xd040, BIT(5), BIT(0));
	phy_set_bits_mmd(phydev, MDIO_MMD_VEND2, 0xd032, 0x00a7);
	return 0;
}

static int zx279132_detect_rtl822x_sds_mode(struct phy_device *phydev, int speed,
					    int cur_sds_mode)
{
	int val, mode;

	val = phy_read_mmd(phydev, MDIO_MMD_VEND1, 0x7580);
	if (val >= 0) {
		mode = val & 0x1f;
		if (mode == ZX_RTL822X_SDS_SGMII ||
		    mode == ZX_RTL822X_SDS_HISGMII ||
		    mode == ZX_RTL822X_SDS_2500BASEX)
			return mode;
		if (mode == ZX_RTL822X_SDS_IDLE && cur_sds_mode > 0)
			return cur_sds_mode;
	}

	return (speed == SPEED_2500) ? ZX_RTL822X_SDS_2500BASEX :
				       ZX_RTL822X_SDS_SGMII;
}

static bool zx279132_port_pcs_up(struct zx279132_port *zp, u32 *raw_sts)
{
	struct zx279132_eth *eth = zp->eth;
	u32 v = 0;

	if (zp->miniolt_tpid && eth->has_chip201) {
		if (!zx279133_chip201_read(eth, CHIP201_PCS_LINK_REG, &v)) {
			if (raw_sts)
				*raw_sts = v;
			return !!(v & BIT(1));
		}
		if (raw_sts)
			*raw_sts = 0;
		return false;
	}

	v = nppt_r(eth, 0x0084);
	if (raw_sts)
		*raw_sts = v;
	return !!(v & ZX_NPPT_GLB_PCS_LINK(zp->mac_id));
}

/* Called with phydev->lock held from zx279132_adjust_link() or xmac_pcs_work() */
static void zx279132_xmac_apply_link(struct zx279132_port *zp,
				     struct phy_device *phydev,
				     bool force_reconfig)
{
	struct zx279132_eth *eth = zp->eth;
	int opt, sds_mode;
	int speed = (phydev->speed == SPEED_UNKNOWN) ? SPEED_1000 : phydev->speed;
	int duplex = (phydev->duplex == DUPLEX_UNKNOWN) ? DUPLEX_FULL : phydev->duplex;
	bool pcs_up = zx279132_port_pcs_up(zp, NULL);

	opt = phy_read_mmd(phydev, MDIO_MMD_VEND1, 0x697a);
	if (opt >= 0 && (opt & 0x3f) != 0) {
		zx279132_rtl822x_serdes_setup(phydev, false);
		msleep(20);
		force_reconfig = true;
	}

	sds_mode = zx279132_detect_rtl822x_sds_mode(phydev, phydev->speed,
						    zp->cur_sds_mode);

	if (!force_reconfig &&
	    zp->cur_sds_mode == sds_mode &&
	    zp->cur_xmac_speed == speed &&
	    zp->cur_xmac_duplex == duplex &&
	    pcs_up) {
		if (zp->miniolt_tpid && eth->has_chip201) {
			zx279133_chip201_modify(eth, CHIP201_XMAC_REG(3, 0x010),
						BIT(0), 0);
			zx279133_chip201_modify(eth, CHIP201_XMAC_REG(3, 0x000),
						BIT(0), 0);
			zx279133_chip201_update_shaper(zp, speed);
		} else {
			void __iomem *xmac = eth->nppt + ZX_NPPT_XMAC_BASE(zp->mac_id);

			set_clr_bits(xmac + 0x010, BIT(0), 0);
			set_clr_bits(xmac + 0x000, BIT(0), 0);
		}
		zp->xmac_pcs_fail_cnt = 0;
		zp->xmac_pcs_up = true;
		return;
	}

	if (zp->miniolt_tpid && eth->has_chip201) {
		zx279133_chip201_xmac3_config(eth, sds_mode, speed, duplex,
					      true);
		zx279133_chip201_update_shaper(zp, speed);
	} else {
		zx279132_xmac_hw_config(eth, zp->mac_id, sds_mode, speed,
					duplex, true);
	}
	zp->cur_sds_mode = sds_mode;
	zp->cur_xmac_speed = speed;
	zp->cur_xmac_duplex = duplex;
	zp->xmac_pcs_up = zx279132_port_pcs_up(zp, NULL);
}

static void zx279132_xmac_pcs_work(struct work_struct *work)
{
	struct zx279132_port *zp = container_of(to_delayed_work(work),
						struct zx279132_port,
						xmac_pcs_work);
	struct net_device *ndev = zp->ndev;
	struct zx279132_eth *eth = zp->eth;
	struct phy_device *phydev = READ_ONCE(ndev->phydev);
	u32 raw_pcs = 0;
	int sds_mode;
	bool pcs_up;

	if (!netif_running(ndev) || !phydev || !zp->link)
		return;

	mutex_lock(&phydev->lock);
	if (!netif_running(ndev) || !zp->link) {
		mutex_unlock(&phydev->lock);
		return;
	}

	if (zp->miniolt_tpid && eth->has_chip201) {
		u32 trunk_pcs = 0;

		if (!(nppt_r(eth, 0x0084) & BIT(0)) ||
		    (!zx279133_chip201_read(eth, CHIP201_PCS_LINK_REG, &trunk_pcs) &&
		     !(trunk_pcs & BIT(0)))) {
			netdev_warn(ndev,
				    "10G inner trunk down (soc=0x%08x chip201=0x%08x), re-initializing\n",
				    nppt_r(eth, 0x0084), trunk_pcs);
			zx279133_chip201_trunk_init(eth);
		}
	}

	sds_mode = zx279132_detect_rtl822x_sds_mode(phydev, zp->speed,
						    zp->cur_sds_mode);
	pcs_up = zx279132_port_pcs_up(zp, &raw_pcs);

	if (sds_mode != zp->cur_sds_mode) {
		zp->xmac_pcs_fail_cnt = 0;
		zx279132_xmac_apply_link(zp, phydev, true);
	} else if (!pcs_up) {
		zp->xmac_pcs_fail_cnt++;
		if (zp->xmac_pcs_fail_cnt >= 4U) {
			zp->xmac_pcs_fail_cnt = 0;
			zx279132_xmac_apply_link(zp, phydev, true);
		}
	} else {
		zp->xmac_pcs_fail_cnt = 0;
		if (sds_mode == ZX_RTL822X_SDS_SGMII) {
			if (zp->miniolt_tpid && eth->has_chip201)
				zx279133_chip201_xmac3_sync_sgmii(eth, zp->speed);
			else
				zx279132_xmac_sync_sgmii_an(eth, zp->mac_id,
							    zp->speed);
		}
		if (!zp->xmac_pcs_up) {
			zp->xmac_pcs_up = true;
			netdev_info(ndev,
				    "XPCS%u link up (sds=0x%02x speed=%d pcs=0x%08x)\n",
				    zp->miniolt_tpid ? 3U : zp->mac_id,
				    sds_mode, zp->speed, raw_pcs);
		}
	}
	mutex_unlock(&phydev->lock);

	if (zp->link && netif_running(ndev))
		schedule_delayed_work(&zp->xmac_pcs_work,
				      msecs_to_jiffies(zp->xmac_pcs_up ? 1000 : 250));
}

static void zx279132_adjust_link(struct net_device *ndev)
{
	struct zx279132_port *zp = netdev_priv(ndev);
	struct zx279132_eth *eth = zp->eth;
	struct phy_device *phydev = ndev->phydev;
	bool changed;
	int old_link = zp->link;

	changed = (zp->link != phydev->link) ||
		  (phydev->link &&
		   (zp->speed != phydev->speed || zp->duplex != phydev->duplex));

	zp->link = phydev->link;
	zp->speed = phydev->speed;
	zp->duplex = phydev->duplex;

	if (zp->is_xmac) {
		if (phydev->link) {
			if (changed) {
				zp->xmac_pcs_fail_cnt = 0;
				zx279132_xmac_apply_link(zp, phydev, !old_link);
			} else if (zp->miniolt_tpid && eth->has_chip201) {
				zx279133_chip201_modify(eth,
							CHIP201_XMAC_REG(3, 0x010),
							BIT(0), 0);
				zx279133_chip201_modify(eth,
							CHIP201_XMAC_REG(3, 0x000),
							BIT(0), 0);
			} else {
				void __iomem *xmac =
					eth->nppt + ZX_NPPT_XMAC_BASE(zp->mac_id);

				set_clr_bits(xmac + 0x010, BIT(0), 0);
				set_clr_bits(xmac + 0x000, BIT(0), 0);
			}
			mod_delayed_work(system_wq, &zp->xmac_pcs_work,
					 msecs_to_jiffies(250));
		} else {
			cancel_delayed_work(&zp->xmac_pcs_work);
			if (zp->miniolt_tpid && eth->has_chip201) {
				zx279133_chip201_update_shaper(zp, 0);
				zx279133_chip201_modify(eth,
							CHIP201_XMAC_REG(3, 0x010),
							0, BIT(0));
				zx279133_chip201_modify(eth,
							CHIP201_XMAC_REG(3, 0x000),
							0, BIT(0));
			} else {
				void __iomem *xmac =
					eth->nppt + ZX_NPPT_XMAC_BASE(zp->mac_id);

				set_clr_bits(xmac + 0x010, 0, BIT(0));
				set_clr_bits(xmac + 0x000, 0, BIT(0));
			}
			zp->cur_sds_mode = -1;
			zp->xmac_pcs_up = false;
		}
		if (changed)
			phy_print_status(phydev);
		return;
	} else {
		u32 smac = NPPT_SMAC_BASE(zp->mac_id);
		u32 ctrl, old_dup;

		if (!phydev->link) {
			set_clr_bits(eth->nppt + smac + 0x000, 0, 0x3U);
			if (changed)
				phy_print_status(phydev);
			return;
		}

		ctrl = nppt_r(eth, smac + 0x000) & ~0x3U;
		old_dup = ctrl & 0x2000U;

		switch (phydev->speed) {
		case SPEED_1000:
			ctrl = (phydev->duplex == DUPLEX_FULL) ?
			       ((ctrl & ~0x8000U) | 0x2000U) : (ctrl & ~0xa000U);
			break;
		case SPEED_100:
			ctrl = (phydev->duplex == DUPLEX_FULL) ?
			       (ctrl | 0xe000U) : ((ctrl & ~0x2000U) | 0xc000U);
			break;
		case SPEED_10:
		default:
			ctrl = (phydev->duplex == DUPLEX_FULL) ?
			       ((ctrl | 0xa000U) & ~0x4000U) :
			       ((ctrl & ~0x6000U) | 0x8000U);
			break;
		}

		if (!old_link || (ctrl & 0x2000U) != old_dup) {
			zx279132_mac_reset_bits(eth, BIT(zp->mac_id));
			nppt_w(eth, smac + 0x000, ctrl);
			if (phydev->duplex == DUPLEX_FULL)
				set_clr_bits(eth->nppt + NPPT_SOPC_HALF_MODE,
					     0, BIT(zp->mac_id));
			else
				set_clr_bits(eth->nppt + NPPT_SOPC_HALF_MODE,
					     BIT(zp->mac_id), 0);
			nppt_w(eth, smac + 0x004, 0x3fffU);
			nppt_w(eth, smac + 0x008, 0x80000001U);
			set_clr_bits(eth->nppt + smac + 0xb00, 0x200U, 0);
			nppt_w(eth, smac + 0x0e0, 0x00011200U);
			if (phydev->duplex == DUPLEX_FULL) {
				set_clr_bits(eth->nppt + smac + 0xd00, 0x2U, 0);
				set_clr_bits(eth->nppt + smac + 0xd30, 0x20U, 0);
			} else {
				set_clr_bits(eth->nppt + smac + 0xd00, 0, 0x2U);
				set_clr_bits(eth->nppt + smac + 0xd30, 0, 0x20U);
			}
			zx279132_sopc_send_enable(eth, zp->mac_id);
		} else {
			nppt_w(eth, smac + 0x000, ctrl);
		}

		nppt_w(eth, smac + 0x000, ctrl | 0x3U);
	}

	if (changed)
		phy_print_status(phydev);
}

/* ---------- Data Path (TX Reclaim, NAPI RX, IRQ, Xmit) ---------- */

static void zx279132_wake_tx_queues(struct zx279132_eth *eth)
{
	const struct zx279132_pon_np_ops *ops;
	int i;

	for (i = 0; i < eth->nr_ports; i++) {
		struct zx279132_port *zp = eth->ports[i];

		if (zp && zp->ndev && netif_running(zp->ndev) &&
		    netif_queue_stopped(zp->ndev))
			netif_wake_queue(zp->ndev);
	}

	rcu_read_lock();
	ops = rcu_dereference(eth->pon_ops);
	if (ops && ops->set_tx_queue)
		ops->set_tx_queue(READ_ONCE(eth->pon_priv), false);
	rcu_read_unlock();
}

static void zx279132_stop_tx_queues(struct zx279132_eth *eth)
{
	const struct zx279132_pon_np_ops *ops;
	int i;

	for (i = 0; i < eth->nr_ports; i++) {
		struct zx279132_port *zp = eth->ports[i];

		if (zp && zp->ndev && netif_running(zp->ndev))
			netif_stop_queue(zp->ndev);
	}

	rcu_read_lock();
	ops = rcu_dereference(eth->pon_ops);
	if (ops && ops->set_tx_queue)
		ops->set_tx_queue(READ_ONCE(eth->pon_priv), true);
	rcu_read_unlock();
}

static void zx279132_tx_reclaim(struct zx279132_eth *eth, int budget)
{
	u16 hw_done, done_cnt, inflight, i;

	spin_lock_bh(&eth->tx_lock);
	hw_done = idm_r(eth, IDM_CPU_TX_DONE) & 0xffffU;
	done_cnt = (u16)(hw_done - eth->tx_hw_done_last);
	inflight = (u16)(eth->tx_prod - eth->tx_cons);
	if (done_cnt > inflight)
		done_cnt = inflight;

	for (i = 0; i < done_cnt; i++) {
		u32 slot = eth->tx_cons & (ZX_RING_DESC_DEPTH - 1U);
		struct sk_buff *skb = eth->tx_skb[slot];
		void *buf = eth->tx_buf[slot];
		struct net_device *ndev = eth->tx_ndev[slot];
		u16 len = eth->tx_len[slot];
		dma_addr_t dma = eth->tx_dma[slot];

		if (dma)
			dma_unmap_single(eth->dev, dma, len, DMA_TO_DEVICE);
		eth->tx_skb[slot] = NULL;
		eth->tx_buf[slot] = NULL;
		eth->tx_dma[slot] = 0;
		eth->tx_ndev[slot] = NULL;
		eth->tx_len[slot] = 0;

		if (ndev) {
			struct zx279132_port *zp = netdev_priv(ndev);

			u64_stats_update_begin(&zp->syncp);
			zp->tx_packets++;
			zp->tx_bytes += len;
			u64_stats_update_end(&zp->syncp);
		}
		if (skb)
			napi_consume_skb(skb, budget);
		if (buf)
			kfree(buf);

		eth->tx_cons++;
		eth->tx_hw_done_last++;
	}

	if ((u16)(eth->tx_prod - eth->tx_cons) <= ZX_TX_WAKE_THRESH)
		zx279132_wake_tx_queues(eth);
	spin_unlock_bh(&eth->tx_lock);
}

static enum hrtimer_restart zx279132_tx_timer_fn(struct hrtimer *t)
{
	struct zx279132_eth *eth = container_of(t, struct zx279132_eth, tx_timer);

	if (READ_ONCE(eth->tx_prod) != READ_ONCE(eth->tx_cons)) {
		napi_schedule(&eth->napi);
		hrtimer_forward_now(t, ns_to_ktime(ZX_TX_TIMER_NS));
		return HRTIMER_RESTART;
	}
	return HRTIMER_NORESTART;
}

static bool zx279132_rx_queues_pending(struct zx279132_eth *eth)
{
	u32 i;

	for (i = 0; i < ZX_RX_QUEUES / 2U; i++) {
		if (idm_r(eth, IDM_RX_CNT_BASE + i * 4U))
			return true;
	}
	return false;
}

static void zx279132_bp_flush_refill(struct zx279132_eth *eth,
				     u32 norm_cnt, u32 jumbo_cnt)
{
	if (!norm_cnt && !jumbo_cnt)
		return;

	dma_wmb();
	while (norm_cnt > 0 || jumbo_cnt > 0) {
		u32 nc = min_t(u32, norm_cnt, 0x3ffU);
		u32 jc = min_t(u32, jumbo_cnt, 0x3ffU);

		idm_w(eth, IDM_BP_ADD, nc | (jc << 16));
		norm_cnt -= nc;
		jumbo_cnt -= jc;
	}
}

static int zx279132_napi_poll(struct napi_struct *napi, int budget)
{
	struct zx279132_eth *eth = container_of(napi, struct zx279132_eth, napi);
	u32 norm_refill = 0, jumbo_refill = 0;
	u64 wf_pkts = 0, wf_bytes = 0, wf_drops = 0;
	u64 wf_b_pkts[2] = { 0, 0 }, wf_b_bytes[2] = { 0, 0 };
	struct sk_buff_head wifi_tx_list;
	int work_done = 0;
	unsigned long flags;
	u32 pair_reg = 0;
	u32 q;

	zx279132_tx_reclaim(eth, budget);
	__skb_queue_head_init(&wifi_tx_list);
	rcu_read_lock();

	for (q = 0; q < ZX_RX_QUEUES && work_done < budget; q++) {
		u32 avail, to_proc, i, ack_left, stat;

		if (!(q & 1U)) {
			pair_reg = idm_r(eth, IDM_RX_CNT_BASE + (q >> 1) * 4U);
			if (!pair_reg) {
				q++;
				continue;
			}
		}
		avail = (q & 1U) ? (pair_reg >> 16) : (pair_reg & 0xffffU);
		if (!avail)
			continue;

		to_proc = min_t(u32, avail, (u32)(budget - work_done));
		for (i = 0; i < to_proc; i++) {
			u32 idx = eth->rx_idx[q];
			struct zx279132_idm_rx_desc *desc =
				&eth->rx_rings_va[q * ZX_RING_DESC_DEPTH + idx];
			struct page *norm_page = NULL;
			u32 rel_pfn = 0;
			u32 buf_pa;
			u16 len_flags, omci_hdr;
			u32 pkt_len, max_len, offset = 0;
			bool is_jumbo, is_omci;
			u8 sport;
			void *frame_va = NULL;
			struct net_device *ndev;
			const struct zx279132_pon_np_ops *pon_ops;

			eth->rx_idx[q] = (idx + 1U) & (ZX_RING_DESC_DEPTH - 1U);
			dma_rmb();

			buf_pa = le32_to_cpu(desc->buf_pa);
			len_flags = le16_to_cpu(desc->len_flags);
			pkt_len = len_flags & 0x3fffU;
			is_jumbo = !!(len_flags & BIT(14));
			is_omci = !!(len_flags & BIT(15));
			sport = desc->sport_flags & 0x3fU;
			omci_hdr = get_unaligned_le16(&desc->extra[2]);
			desc->buf_pa = 0;

			if (buf_pa) {
				if (!is_jumbo &&
				    buf_pa >= (u32)ZX_DDR_BASE_PA &&
				    !(buf_pa & ~PAGE_MASK)) {
					rel_pfn = (buf_pa >> PAGE_SHIFT) -
						  (u32)ZX_DDR_BASE_PFN;
					if (rel_pfn < ZX_DDR_MAX_PFNS &&
					    __test_and_clear_bit(rel_pfn,
								 eth->norm_in_hw)) {
						norm_page = pfn_to_page(ZX_DDR_BASE_PFN +
									rel_pfn);
						frame_va = page_address(norm_page) +
							   ZX_RX_HEADROOM;
					}
				} else if (is_jumbo &&
					   buf_pa >= (u32)eth->jumbo_pool_pa) {
					offset = buf_pa - (u32)eth->jumbo_pool_pa;
					if (offset + ZX_BP_JUMBO_STRIDE <=
					    eth->jumbo_pool_size)
						frame_va = eth->jumbo_pool_va +
							   offset + ZX_RX_HEADROOM;
				}
			}

			max_len = is_jumbo ? (ZX_BP_JUMBO_STRIDE - ZX_RX_HEADROOM) :
					     ZX_BP_NORM_MAX_LEN;
			if (frame_va && pkt_len > 0 && pkt_len <= max_len) {
				if (!is_jumbo)
					dma_sync_single_range_for_cpu(eth->dev,
						buf_pa, ZX_RX_HEADROOM,
						ALIGN(pkt_len, 64),
						DMA_FROM_DEVICE);
				else if (eth->jumbo_pool_cached)
					dma_sync_single_range_for_cpu(eth->dev,
						eth->jumbo_pool_pa,
						offset + ZX_RX_HEADROOM,
						ALIGN(pkt_len, 64),
						DMA_FROM_DEVICE);
			}

			if (!is_jumbo && norm_page && !is_omci &&
			    sport >= ZX_WIFI_SPORT_BASE &&
			    sport < ZX_WIFI_SPORT_BASE + ZX_WIFI_MAX_SLOTS &&
			    pkt_len >= ETH_HLEN && pkt_len <= max_len) {
				u8 wslot = sport - ZX_WIFI_SPORT_BASE;
				struct net_device *wifi_dev =
					rcu_dereference(eth->wifi_devs[wslot]);

				if (likely(wifi_dev && netif_running(wifi_dev))) {
					struct page *new_page;
					u32 new_pa;

					new_page = zx279132_alloc_norm_page(eth,
									    &new_pa);
					if (likely(new_page)) {
						struct sk_buff *skb =
							napi_build_skb(page_address(norm_page),
								       PAGE_SIZE);

						if (likely(skb)) {
							u8 wb = READ_ONCE(eth->wifi_slot_band[wslot]) & 1U;

							eth->norm_bp_va[eth->norm_wr_idx] =
								cpu_to_be32(new_pa);
							eth->norm_wr_idx =
								(eth->norm_wr_idx + 1U) &
								(ZX_BP_RING_DEPTH - 1U);
							norm_refill++;
							norm_page = NULL;

							skb_mark_for_recycle(skb);
							skb_reserve(skb, ZX_RX_HEADROOM);
							__skb_put(skb, pkt_len);
							skb->dev = wifi_dev;
							skb_reset_mac_header(skb);
							skb_set_network_header(skb, ETH_HLEN);
							skb->protocol = eth_hdr(skb)->h_proto;
							skb->ip_summed = CHECKSUM_UNNECESSARY;

							__skb_queue_tail(&wifi_tx_list, skb);
							wf_pkts++;
							wf_bytes += pkt_len;
							wf_b_pkts[wb]++;
							wf_b_bytes[wb] += pkt_len;
						} else {
							u32 new_pfn = (new_pa >> PAGE_SHIFT) -
								      (u32)ZX_DDR_BASE_PFN;

							if (new_pfn < ZX_DDR_MAX_PFNS)
								__clear_bit(new_pfn,
									    eth->norm_in_hw);
							page_pool_put_full_page(eth->norm_page_pool,
										new_page, false);
							wf_drops++;
						}
					} else {
						wf_drops++;
					}
				} else {
					wf_drops++;
				}
			} else if (frame_va && is_omci && pkt_len > 0 && pkt_len <= max_len) {
				rcu_read_lock();
				pon_ops = rcu_dereference(eth->pon_ops);
				if (pon_ops && pon_ops->rx_omci)
					pon_ops->rx_omci(READ_ONCE(eth->pon_priv),
							 frame_va, pkt_len, omci_hdr);
				rcu_read_unlock();
			} else if (frame_va && sport == 0U &&
				   pkt_len >= ETH_HLEN && pkt_len <= max_len) {
				pon_ops = rcu_dereference(eth->pon_ops);
				if (pon_ops && pon_ops->rx_data)
					pon_ops->rx_data(READ_ONCE(eth->pon_priv),
							 napi, frame_va, pkt_len,
							 sport, 0, 0, 0, 0);
			} else {
				ndev = (sport < ZX_MAX_NP_PORTS) ?
				       eth->np_port_to_ndev[sport] : NULL;

				if (frame_va && ndev && netif_running(ndev) &&
				    pkt_len >= ETH_HLEN && pkt_len <= max_len) {
					struct zx279132_port *zp = netdev_priv(ndev);
					u32 hdr_skip = 0U, out_len = pkt_len;
					bool drop = false;

					if (zp->miniolt_tpid) {
						if (pkt_len < ETH_HLEN + 4U ||
						    get_unaligned_be16(frame_va + 2 * ETH_ALEN) != zp->miniolt_tpid) {
							drop = true;
						} else {
							hdr_skip = 4U;
							out_len = pkt_len - 4U;
						}
					}

					if (drop) {
						u64_stats_update_begin(&zp->syncp);
						zp->rx_dropped++;
						u64_stats_update_end(&zp->syncp);
					} else {
						struct sk_buff *skb = napi_alloc_skb(napi, out_len);

						if (likely(skb)) {
							if (hdr_skip) {
								skb_put_data(skb, frame_va, 2 * ETH_ALEN);
								skb_put_data(skb,
									     frame_va + 2 * ETH_ALEN + hdr_skip,
									     pkt_len - (2 * ETH_ALEN + hdr_skip));
							} else {
								skb_put_data(skb, frame_va, out_len);
							}
							skb->protocol = eth_type_trans(skb, ndev);
							napi_gro_receive(napi, skb);
							u64_stats_update_begin(&zp->syncp);
							zp->rx_packets++;
							zp->rx_bytes += out_len;
							u64_stats_update_end(&zp->syncp);
						} else {
							u64_stats_update_begin(&zp->syncp);
							zp->rx_dropped++;
							u64_stats_update_end(&zp->syncp);
						}
					}
				} else if (ndev) {
					struct zx279132_port *zp = netdev_priv(ndev);

					u64_stats_update_begin(&zp->syncp);
					zp->rx_dropped++;
					u64_stats_update_end(&zp->syncp);
				}
			}

			if (!is_jumbo && norm_page) {
				if (frame_va) {
					u32 sync_len = ALIGN(min_t(u32,
						max_t(u32, pkt_len, 64U),
						max_len), 64);

					dma_sync_single_range_for_device(eth->dev,
						buf_pa, ZX_RX_HEADROOM,
						sync_len, DMA_FROM_DEVICE);
				}
				__set_bit(rel_pfn, eth->norm_in_hw);
				eth->norm_bp_va[eth->norm_wr_idx] =
					cpu_to_be32(buf_pa);
				eth->norm_wr_idx =
					(eth->norm_wr_idx + 1U) &
					(ZX_BP_RING_DEPTH - 1U);
				norm_refill++;
			} else if (is_jumbo && buf_pa) {
				if (frame_va && eth->jumbo_pool_cached) {
					u32 sync_len = ALIGN(min_t(u32,
						max_t(u32, pkt_len, 64U),
						max_len), 64);

					dma_sync_single_range_for_device(eth->dev,
						eth->jumbo_pool_pa,
						offset + ZX_RX_HEADROOM,
						sync_len, DMA_FROM_DEVICE);
				}
				eth->jumbo_bp_va[eth->jumbo_wr_idx] =
					cpu_to_be32(buf_pa);
				eth->jumbo_wr_idx =
					(eth->jumbo_wr_idx + 1U) &
					(ZX_BP_RING_DEPTH - 1U);
				jumbo_refill++;
			}

			work_done++;
		}

		ack_left = to_proc;
		while (ack_left > 0) {
			u32 chunk = min_t(u32, ack_left, 0x7ffU);

			readl_poll_timeout_atomic(eth->nppt + NPPT_IDM_BASE +
						  IDM_CPU_RX_ACK,
						  stat, !(stat & BIT(31)),
						  1, 1000);
			idm_w(eth, IDM_CPU_RX_ACK, chunk | (q << 12));
			ack_left -= chunk;
		}
	}

	zx279132_bp_flush_refill(eth, norm_refill, jumbo_refill);

	while (!skb_queue_empty(&wifi_tx_list)) {
		struct sk_buff *skb = __skb_dequeue(&wifi_tx_list);

		if (likely(netif_running(skb->dev))) {
			dev_queue_xmit(skb);
		} else {
			napi_consume_skb(skb, budget);
			wf_drops++;
		}
	}
	rcu_read_unlock();

	if (wf_pkts) {
		atomic64_add(wf_pkts, &eth->wifi_fast_pkts);
		atomic64_add(wf_bytes, &eth->wifi_fast_bytes);
	}
	if (wf_drops)
		atomic64_add(wf_drops, &eth->wifi_fast_drops);
	if (wf_b_pkts[0]) {
		atomic64_add(wf_b_pkts[0], &eth->wifi_band_pkts[0]);
		atomic64_add(wf_b_bytes[0], &eth->wifi_band_bytes[0]);
	}
	if (wf_b_pkts[1]) {
		atomic64_add(wf_b_pkts[1], &eth->wifi_band_pkts[1]);
		atomic64_add(wf_b_bytes[1], &eth->wifi_band_bytes[1]);
	}

	if (work_done < budget && napi_complete_done(napi, work_done)) {
		spin_lock_irqsave(&eth->irq_lock, flags);
		eth->idm_mask_shadow &= ~IDM_CPU_IRQ_MASK;
		idm_w(eth, IDM_INT_MASK, eth->idm_mask_shadow);
		spin_unlock_irqrestore(&eth->irq_lock, flags);

		/* Prevent level-IRQ race if frames arrived during completion */
		if (zx279132_rx_queues_pending(eth) && napi_schedule_prep(napi)) {
			spin_lock_irqsave(&eth->irq_lock, flags);
			eth->idm_mask_shadow |= IDM_CPU_IRQ_MASK;
			idm_w(eth, IDM_INT_MASK, eth->idm_mask_shadow);
			spin_unlock_irqrestore(&eth->irq_lock, flags);
			__napi_schedule(napi);
		}
	}

	return work_done;
}

static irqreturn_t zx279132_idm_irq(int irq, void *dev_id)
{
	struct zx279132_eth *eth = dev_id;
	unsigned long flags;

	spin_lock_irqsave(&eth->irq_lock, flags);
	eth->idm_mask_shadow |= IDM_CPU_IRQ_MASK;
	idm_w(eth, IDM_INT_MASK, eth->idm_mask_shadow);
	spin_unlock_irqrestore(&eth->irq_lock, flags);

	napi_schedule(&eth->napi);
	return IRQ_HANDLED;
}

static netdev_tx_t zx279132_start_xmit(struct sk_buff *skb,
				       struct net_device *ndev)
{
	struct zx279132_port *zp = netdev_priv(ndev);
	struct zx279132_eth *eth = zp->eth;
	struct zx279132_idm_tx_desc *desc;
	dma_addr_t dma_addr;
	u16 inflight;
	u32 slot, pkt_len;

	if ((u16)(READ_ONCE(eth->tx_prod) - READ_ONCE(eth->tx_cons)) >= 32U)
		zx279132_tx_reclaim(eth, 0);

	if (unlikely((u16)(READ_ONCE(eth->tx_prod) -
			   READ_ONCE(eth->tx_cons)) >= ZX_TX_MAX_INFLIGHT)) {
		spin_lock_bh(&eth->tx_lock);
		if ((u16)(eth->tx_prod - eth->tx_cons) >= ZX_TX_MAX_INFLIGHT) {
			zx279132_stop_tx_queues(eth);
			spin_unlock_bh(&eth->tx_lock);
			return NETDEV_TX_BUSY;
		}
		spin_unlock_bh(&eth->tx_lock);
	}

	skb = skb_share_check(skb, GFP_ATOMIC);
	if (!skb) {
		u64_stats_update_begin(&zp->syncp);
		zp->tx_dropped++;
		u64_stats_update_end(&zp->syncp);
		return NETDEV_TX_OK;
	}

	if (skb_linearize(skb)) {
		dev_kfree_skb_any(skb);
		u64_stats_update_begin(&zp->syncp);
		zp->tx_dropped++;
		u64_stats_update_end(&zp->syncp);
		return NETDEV_TX_OK;
	}

	if (skb_put_padto(skb, ETH_ZLEN)) {
		u64_stats_update_begin(&zp->syncp);
		zp->tx_dropped++;
		u64_stats_update_end(&zp->syncp);
		return NETDEV_TX_OK;
	}

	if (zp->miniolt_tpid) {
		if (skb_cow_head(skb, VLAN_HLEN)) {
			dev_kfree_skb_any(skb);
			u64_stats_update_begin(&zp->syncp);
			zp->tx_dropped++;
			u64_stats_update_end(&zp->syncp);
			return NETDEV_TX_OK;
		}
		skb_push(skb, VLAN_HLEN);
		memmove(skb->data, skb->data + VLAN_HLEN, 2 * ETH_ALEN);
		put_unaligned_be16(zp->miniolt_tpid, skb->data + 2 * ETH_ALEN);
		put_unaligned_be16(0U, skb->data + 2 * ETH_ALEN + 2);
	}

	/* SOPC mode 0 inserts padding & hardware Ethernet FCS on LAN egress */
	pkt_len = skb->len;
	if (unlikely(pkt_len > 0x3fffU)) {
		dev_kfree_skb_any(skb);
		u64_stats_update_begin(&zp->syncp);
		zp->tx_dropped++;
		u64_stats_update_end(&zp->syncp);
		return NETDEV_TX_OK;
	}

	dma_addr = dma_map_single(eth->dev, skb->data, pkt_len, DMA_TO_DEVICE);
	if (dma_mapping_error(eth->dev, dma_addr) || upper_32_bits(dma_addr)) {
		if (!dma_mapping_error(eth->dev, dma_addr))
			dma_unmap_single(eth->dev, dma_addr, pkt_len,
					 DMA_TO_DEVICE);
		dev_kfree_skb_any(skb);
		u64_stats_update_begin(&zp->syncp);
		zp->tx_dropped++;
		u64_stats_update_end(&zp->syncp);
		return NETDEV_TX_OK;
	}

	spin_lock_bh(&eth->tx_lock);
	inflight = (u16)(eth->tx_prod - eth->tx_cons);
	if (inflight >= ZX_TX_MAX_INFLIGHT) {
		zx279132_stop_tx_queues(eth);
		spin_unlock_bh(&eth->tx_lock);
		dma_unmap_single(eth->dev, dma_addr, pkt_len, DMA_TO_DEVICE);
		dev_kfree_skb_any(skb);
		u64_stats_update_begin(&zp->syncp);
		zp->tx_dropped++;
		u64_stats_update_end(&zp->syncp);
		return NETDEV_TX_OK;
	}

	slot = eth->tx_prod & (ZX_RING_DESC_DEPTH - 1U);
	desc = &eth->tx_rings_va[slot];
	memset(desc, 0, sizeof(*desc));
	desc->buf_pa = cpu_to_le32((u32)dma_addr);
	desc->len_type = cpu_to_le16(((u16)pkt_len & 0x3fffU) << 1);
	desc->offset = 0;
	desc->inport_flags = 0x0fU;
	desc->outport_ctrl = 0x40U | (zp->np_port & 0x3fU);

	eth->tx_skb[slot] = skb;
	eth->tx_buf[slot] = NULL;
	eth->tx_dma[slot] = dma_addr;
	eth->tx_len[slot] = (u16)pkt_len;
	eth->tx_ndev[slot] = ndev;
	eth->tx_prod++;

	dma_wmb();
	idm_w(eth, IDM_CPU_TX_DOORBELL, 1U << 17);

	if ((u16)(eth->tx_prod - eth->tx_cons) >= ZX_TX_MAX_INFLIGHT)
		zx279132_stop_tx_queues(eth);

	if (!hrtimer_active(&eth->tx_timer))
		hrtimer_start(&eth->tx_timer, ns_to_ktime(ZX_TX_TIMER_NS),
			      HRTIMER_MODE_REL);

	spin_unlock_bh(&eth->tx_lock);
	return NETDEV_TX_OK;
}

/* ---------- Netdev Ops & Ethtool ---------- */

static void zx279132_set_local_mac(struct zx279132_eth *eth, const u8 *mac)
{
	nppt_w(eth, NPPT_SPA_LOCAL_MAC_LO,
	       ((u32)mac[2] << 24) | ((u32)mac[3] << 16) |
	       ((u32)mac[4] << 8) | (u32)mac[5]);
	nppt_w(eth, NPPT_SPA_LOCAL_MAC_HI,
	       ((u32)mac[0] << 8) | (u32)mac[1]);
}

static int zx279132_set_mac_address(struct net_device *ndev, void *p)
{
	struct zx279132_port *zp = netdev_priv(ndev);
	int ret;

	ret = eth_mac_addr(ndev, p);
	if (ret)
		return ret;

	zx279132_set_local_mac(zp->eth, ndev->dev_addr);
	return 0;
}

static int zx279132_open(struct net_device *ndev)
{
	struct zx279132_port *zp = netdev_priv(ndev);
	struct phy_device *phydev;
	int ret;

	if (!zp->phy_np)
		return -ENODEV;

	if (zp->is_xmac) {
		phydev = of_phy_find_device(zp->phy_np);
		if (!phydev) {
			netdev_err(ndev, "failed to find PHY %pOF\n", zp->phy_np);
			return -ENODEV;
		}
		__set_bit(PHY_INTERFACE_MODE_2500BASEX, phydev->host_interfaces);
		__set_bit(PHY_INTERFACE_MODE_SGMII, phydev->host_interfaces);
		ret = phy_connect_direct(ndev, phydev, zx279132_adjust_link,
					 zp->phy_mode);
		put_device(&phydev->mdio.dev);
		if (ret) {
			netdev_err(ndev, "failed to connect PHY %pOF: %d\n",
				   zp->phy_np, ret);
			return ret;
		}
		phy_resume(phydev);
		msleep(20);
		zx279132_rtl822x_init(phydev);
	} else {
		phydev = of_phy_connect(ndev, zp->phy_np, zx279132_adjust_link,
					0, zp->phy_mode);
		if (!phydev) {
			netdev_err(ndev, "failed to connect PHY %pOF\n", zp->phy_np);
			return -ENODEV;
		}
	}

	phy_support_asym_pause(phydev);
	zp->link = 0;
	zp->speed = SPEED_UNKNOWN;
	zp->duplex = DUPLEX_UNKNOWN;
	zp->cur_sds_mode = -1;
	zp->cur_xmac_speed = SPEED_UNKNOWN;
	zp->cur_xmac_duplex = DUPLEX_UNKNOWN;
	zp->sgmii_force_no_an = false;
	zp->xmac_pcs_up = false;
	zp->xmac_pcs_fail_cnt = 0;

	zx279132_set_local_mac(zp->eth, ndev->dev_addr);
	phy_start(phydev);
	netif_start_queue(ndev);
	return 0;
}

static int zx279132_stop(struct net_device *ndev)
{
	struct zx279132_port *zp = netdev_priv(ndev);
	struct zx279132_eth *eth = zp->eth;
	u16 c;

	if (zp->is_xmac)
		cancel_delayed_work_sync(&zp->xmac_pcs_work);

	netif_stop_queue(ndev);
	spin_lock_bh(&eth->tx_lock);
	for (c = eth->tx_cons; c != eth->tx_prod; c++) {
		u32 slot = c & (ZX_RING_DESC_DEPTH - 1U);

		if (eth->tx_ndev[slot] == ndev)
			eth->tx_ndev[slot] = NULL;
	}
	spin_unlock_bh(&eth->tx_lock);
	if (zp->is_xmac) {
		if (zp->miniolt_tpid && eth->has_chip201) {
			zx279133_chip201_modify(eth, CHIP201_XMAC_REG(3, 0x010),
						0, BIT(0));
			zx279133_chip201_modify(eth, CHIP201_XMAC_REG(3, 0x000),
						0, BIT(0));
		} else {
			void __iomem *xmac =
				eth->nppt + ZX_NPPT_XMAC_BASE(zp->mac_id);

			set_clr_bits(xmac + 0x010, 0, BIT(0));
			set_clr_bits(xmac + 0x000, 0, BIT(0));
		}
	} else {
		set_clr_bits(eth->nppt + NPPT_SMAC_BASE(zp->mac_id) + 0x000,
			     0, 0x3U);
	}

	if (ndev->phydev) {
		phy_stop(ndev->phydev);
		phy_disconnect(ndev->phydev);
	}
	return 0;
}

static void zx279132_get_stats64(struct net_device *ndev,
				 struct rtnl_link_stats64 *s)
{
	struct zx279132_port *zp = netdev_priv(ndev);
	unsigned int start;

	do {
		start = u64_stats_fetch_begin(&zp->syncp);
		s->rx_packets = zp->rx_packets;
		s->rx_bytes = zp->rx_bytes;
		s->tx_packets = zp->tx_packets;
		s->tx_bytes = zp->tx_bytes;
		s->tx_dropped = zp->tx_dropped;
		s->rx_dropped = zp->rx_dropped;
	} while (u64_stats_fetch_retry(&zp->syncp, start));

	s->rx_packets += atomic64_read(&zp->hw_rx_packets);
	s->rx_bytes += atomic64_read(&zp->hw_rx_bytes);
	s->tx_packets += atomic64_read(&zp->hw_tx_packets);
	s->tx_bytes += atomic64_read(&zp->hw_tx_bytes);
}

static const struct net_device_ops zx279132_netdev_ops = {
	.ndo_open = zx279132_open,
	.ndo_stop = zx279132_stop,
	.ndo_start_xmit = zx279132_start_xmit,
	.ndo_set_mac_address = zx279132_set_mac_address,
	.ndo_validate_addr = eth_validate_addr,
	.ndo_get_stats64 = zx279132_get_stats64,
	.ndo_setup_tc = zx279132_eth_setup_tc,
};

static const char zx279132_gstrings_stats[][ETH_GSTRING_LEN] = {
	"rx_packets",
	"rx_bytes",
	"tx_packets",
	"tx_bytes",
	"rx_dropped",
	"tx_dropped",
	"idm_tx_dma_pkts",
	"idm_tx_dma_len0",
	"idm_tx_sipc_pkts",
	"idm_tx_desc_stat",
	"idm_bp_rd_stat",
	"idm_rx_smct_pkts",
	"idm_tx_done_idx",
	"idm_axi_rd_stat",
	"idm_axi_wr_stat",
	"sipc_cnt0",
	"sipc_cnt1",
	"ppu_cnt0",
	"ppu_cnt1",
	"ppu_cnt2",
	"smac_ctrl",
	"ppu_me0_drop",
	"ppu_me0_drop_pc",
	"nppt_rst_ctrl",
	"greg_bp_cfg",
	"isu_ctrl",
	"odma_ctrl",
	"ssch_ctrl",
	"qmg_cnt0",
	"idm_int_stat",
	"usch_ctrl",
	"usch_in_pkts",
	"usch_sop_cnt",
	"usch_eop_cnt",
	"uopc_ctrl",
	"uopc_sch_act",
	"uopc_pkt_cnt",
	"uopc_xgem_cnt",
	"uopc_txd_frm",
	"uopc_omci_cnt",
	"uopc_nomci_cnt",
	"uopc_len_err",
	"uopc2mac_rdy0",
	"uopc_omci_flg",
	"uopc_desc_len",
	"smct_ctrl_c008",
	"uopc_txd_oct_l",
	"uopc_fcs_cnt",
	"uopc_mac_rd_err",
	"uopc_pkt_des0",
	"uopc_mac_des1_lo",
	"spa_stat_8c00",
	"spa_stat_8c04",
	"spa_stat_8c98",
	"smct_drop_c0f0",
	"red_in_sh_max",
	"red_uopc_rcy",
	"red_sopc_rcy",
	"red_in_drop",
	"red_in_up_fwd",
	"red_core_200b0",
	"red_up_qfull",
	"red_odma_req",
	"red_ramin_rls",
	"red_age_rls",
	"red_all_in_rls",
	"red_tail_drop",
	"smct_pmau_cnt",
	"smct_uopc_cnt",
	"uopc_dma_cnt",
	"uopc_rls_bp",
	"uopc_pkt_des1",
	"uopc_pkt_des2",
};

static int zx279132_get_sset_count(struct net_device *ndev, int sset)
{
	switch (sset) {
	case ETH_SS_STATS:
		return ARRAY_SIZE(zx279132_gstrings_stats);
	default:
		return -EOPNOTSUPP;
	}
}

static void zx279132_get_strings(struct net_device *ndev, u32 stringset,
				 u8 *data)
{
	int i;

	if (stringset != ETH_SS_STATS)
		return;

	for (i = 0; i < ARRAY_SIZE(zx279132_gstrings_stats); i++)
		ethtool_puts(&data, zx279132_gstrings_stats[i]);
}

static void zx279132_get_ethtool_stats(struct net_device *ndev,
				       struct ethtool_stats *stats, u64 *data)
{
	struct zx279132_port *zp = netdev_priv(ndev);
	struct zx279132_eth *eth = zp->eth;
	unsigned int start;

	static_assert(ARRAY_SIZE(zx279132_gstrings_stats) == 73);

	do {
		start = u64_stats_fetch_begin(&zp->syncp);
		data[0] = zp->rx_packets;
		data[1] = zp->rx_bytes;
		data[2] = zp->tx_packets;
		data[3] = zp->tx_bytes;
		data[4] = zp->rx_dropped;
		data[5] = zp->tx_dropped;
	} while (u64_stats_fetch_retry(&zp->syncp, start));

	data[0] += atomic64_read(&zp->hw_rx_packets);
	data[1] += atomic64_read(&zp->hw_rx_bytes);
	data[2] += atomic64_read(&zp->hw_tx_packets);
	data[3] += atomic64_read(&zp->hw_tx_bytes);

	data[6] = idm_r(eth, 0x180);
	data[7] = idm_r(eth, 0x188) >> 16;
	data[8] = idm_r(eth, 0x194);
	data[9] = idm_r(eth, 0x1d8);
	data[10] = idm_r(eth, 0x1ec);
	data[11] = idm_r(eth, 0x208);
	data[12] = idm_r(eth, IDM_CPU_TX_DONE) & 0xffffU;
	data[13] = idm_r(eth, 0x198);
	data[14] = idm_r(eth, 0x19c);
	data[15] = nppt_r(eth, 0x4054);
	data[16] = nppt_r(eth, 0x4058);
	data[17] = readl(eth->pps + 0x09a0b8);
	data[18] = readl(eth->pps + 0x09a0bc);
	data[19] = readl(eth->pps + 0x09a0c0);
	data[20] = zp->is_xmac ?
		   nppt_r(eth, ZX_NPPT_XMAC_BASE(zp->mac_id) + 0x000) :
		   nppt_r(eth, NPPT_SMAC_BASE(zp->mac_id) + 0x000);
	data[21] = readl(eth->pps + 0x090180);
	data[22] = readl(eth->pps + 0x090200);
	data[23] = nppt_r(eth, NPPT_RST_CTRL);
	data[24] = nppt_r(eth, 0x0068);
	data[25] = nppt_r(eth, 0x10000);
	data[26] = nppt_r(eth, 0x14000);
	data[27] = nppt_r(eth, 0x2c000);
	data[28] = nppt_r(eth, 0x24040);
	data[29] = idm_r(eth, IDM_INT_STAT);
	data[30] = nppt_r(eth, 0x28000);
	data[31] = nppt_r(eth, 0x28200);
	data[32] = nppt_r(eth, 0x28204);
	data[33] = nppt_r(eth, 0x28208);
	data[34] = nppt_r(eth, 0x30000);
	data[35] = nppt_r(eth, 0x30004);
	data[36] = nppt_r(eth, 0x30040);
	data[37] = nppt_r(eth, 0x30044);
	data[38] = nppt_r(eth, 0x30070);
	data[39] = nppt_r(eth, 0x3008c);
	data[40] = nppt_r(eth, 0x30094);
	data[41] = nppt_r(eth, 0x30100);
	data[42] = nppt_r(eth, 0x301ac);
	data[43] = nppt_r(eth, 0x301dc);
	data[44] = nppt_r(eth, 0x301e8);
	data[45] = nppt_r(eth, 0x0c008);
	(void)nppt_r(eth, 0x3006c);
	data[46] = nppt_r(eth, 0x30068);
	data[47] = nppt_r(eth, 0x300ec);
	data[48] = nppt_r(eth, 0x30104);
	data[49] = nppt_r(eth, 0x301c0);
	data[50] = nppt_r(eth, 0x301d8);
	data[51] = nppt_r(eth, 0x08c00);
	data[52] = nppt_r(eth, 0x08c04);
	data[53] = nppt_r(eth, 0x08c98);
	data[54] = nppt_r(eth, 0x0c0f0);
	data[55] = nppt_r(eth, 0x20040);
	data[56] = nppt_r(eth, 0x20090);
	data[57] = nppt_r(eth, 0x20094);
	data[58] = nppt_r(eth, 0x2009c);
	data[59] = nppt_r(eth, 0x200a0);
	data[60] = nppt_r(eth, 0x200b0);
	data[61] = nppt_r(eth, 0x200c4);
	data[62] = nppt_r(eth, 0x20154);
	data[63] = nppt_r(eth, 0x20158);
	data[64] = nppt_r(eth, 0x2015c);
	data[65] = nppt_r(eth, 0x20164);
	data[66] = nppt_r(eth, 0x201a0);
	data[67] = nppt_r(eth, 0x0c0cc);
	data[68] = nppt_r(eth, 0x0c0f8);
	data[69] = nppt_r(eth, 0x300c0);
	data[70] = nppt_r(eth, 0x300c8);
	data[71] = nppt_r(eth, 0x301c4);
	data[72] = nppt_r(eth, 0x301c8);
}

static const struct ethtool_ops zx279132_ethtool_ops = {
	.get_link = ethtool_op_get_link,
	.get_link_ksettings = phy_ethtool_get_link_ksettings,
	.set_link_ksettings = phy_ethtool_set_link_ksettings,
	.get_strings = zx279132_get_strings,
	.get_sset_count = zx279132_get_sset_count,
	.get_ethtool_stats = zx279132_get_ethtool_stats,
};

/* ---------- Probe & Remove ---------- */

static int zx279132_register_ports(struct zx279132_eth *eth)
{
	static const struct {
		u8 np_port;
		u8 mac_id;
		bool is_xmac;
	} hw_map[ZX_NR_PORTS] = {
		{ .np_port = 6, .mac_id = 1, .is_xmac = true },  /* port@0 -> lan1 (2.5G, XMAC1/XPCS1/SerDes1) */
		{ .np_port = 2, .mac_id = 1, .is_xmac = false }, /* port@1 -> lan2 (1G) */
		{ .np_port = 3, .mac_id = 2, .is_xmac = false }, /* port@2 -> lan3 (1G) */
		{ .np_port = 4, .mac_id = 3, .is_xmac = false }, /* port@3 -> lan4 (1G) */
	};
	struct device_node *ports_np, *port_np;
	int ret;

	ports_np = of_get_child_by_name(eth->dev->of_node, "ports");
	if (!ports_np) {
		dev_err(eth->dev, "missing ports child node\n");
		return -ENODEV;
	}

	for_each_available_child_of_node(ports_np, port_np) {
		struct net_device *ndev;
		struct zx279132_port *zp;
		const char *label = NULL;
		u32 reg;
		u8 mac[ETH_ALEN];

		if (of_property_read_u32(port_np, "reg", &reg) ||
		    reg >= ZX_NR_PORTS)
			continue;

		ndev = alloc_etherdev(sizeof(*zp));
		if (!ndev) {
			of_node_put(port_np);
			of_node_put(ports_np);
			return -ENOMEM;
		}

		if (!of_property_read_string(port_np, "label", &label) && label)
			strscpy(ndev->name, label, IFNAMSIZ);

		SET_NETDEV_DEV(ndev, eth->dev);
		ndev->netdev_ops = &zx279132_netdev_ops;
		ndev->ethtool_ops = &zx279132_ethtool_ops;
		ndev->features |= NETIF_F_HW_TC;
		ndev->hw_features |= NETIF_F_HW_TC;
		ndev->min_mtu = ETH_MIN_MTU;
		ndev->max_mtu = 1500;

		if (!of_get_mac_address(port_np, mac))
			eth_hw_addr_set(ndev, mac);
		else
			eth_hw_addr_random(ndev);

		zp = netdev_priv(ndev);
		zp->eth = eth;
		zp->ndev = ndev;
		zp->port_idx = reg;
		{
			u32 prop;

			zp->np_port = of_property_read_u32(port_np, "zte,np-port", &prop) ?
				      hw_map[reg].np_port : (u8)prop;
			zp->mac_id = of_property_read_u32(port_np, "zte,mac-id", &prop) ?
				     hw_map[reg].mac_id : (u8)prop;
			if (of_property_read_bool(port_np, "zte,is-xmac"))
				zp->is_xmac = true;
			else if (eth->is_zx279133)
				zp->is_xmac = false;
			else
				zp->is_xmac = hw_map[reg].is_xmac;
			if (!of_property_read_u32(port_np, "zte,miniolt-tpid",
						  &prop)) {
				zp->miniolt_tpid = (u16)prop;
				ndev->needed_headroom = VLAN_HLEN;
			}
		}
		zp->cur_sds_mode = -1;
		zp->cur_xmac_speed = SPEED_UNKNOWN;
		zp->cur_xmac_duplex = DUPLEX_UNKNOWN;
		INIT_DELAYED_WORK(&zp->xmac_pcs_work, zx279132_xmac_pcs_work);
		zp->phy_np = of_parse_phandle(port_np, "phy-handle", 0);
		u64_stats_init(&zp->syncp);

		ret = of_get_phy_mode(port_np, &zp->phy_mode);
		if (ret)
			zp->phy_mode = zp->is_xmac ? PHY_INTERFACE_MODE_2500BASEX :
						     PHY_INTERFACE_MODE_GMII;

		ret = register_netdev(ndev);
		if (ret) {
			dev_err(eth->dev, "register_netdev %s failed: %d\n",
				ndev->name, ret);
			of_node_put(zp->phy_np);
			free_netdev(ndev);
			of_node_put(port_np);
			of_node_put(ports_np);
			return ret;
		}

		eth->ports[reg] = zp;
		eth->np_port_to_ndev[zp->np_port] = ndev;
		eth->nr_ports = max_t(int, eth->nr_ports, (int)reg + 1);
	}

	of_node_put(ports_np);
	return 0;
}

static void zx279132_unregister_ports(struct zx279132_eth *eth)
{
	int i;

	for (i = 0; i < ZX_NR_PORTS; i++) {
		struct zx279132_port *zp = eth->ports[i];

		if (!zp)
			continue;
		if (zp->is_xmac)
			cancel_delayed_work_sync(&zp->xmac_pcs_work);
		eth->np_port_to_ndev[zp->np_port] = NULL;
		unregister_netdev(zp->ndev);
		of_node_put(zp->phy_np);
		free_netdev(zp->ndev);
		eth->ports[i] = NULL;
	}
}

static void __iomem *zx279132_ioremap_shared_byname(struct platform_device *pdev,
						    const char *name)
{
	struct resource *res;
	void __iomem *base;

	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, name);
	if (!res)
		return ERR_PTR(-EINVAL);

	base = devm_ioremap(&pdev->dev, res->start, resource_size(res));
	return base ? base : ERR_PTR(-ENOMEM);
}

static int zx279132_eth_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct zx279132_eth *eth;
	int i, ret;

	static_assert(sizeof(struct zx279132_idm_tx_desc) == 32);
	static_assert(sizeof(struct zx279132_idm_rx_desc) == 32);
	static_assert(offsetof(struct zx279132_idm_tx_desc, omci_ctrl) == 20);
	static_assert(offsetof(struct zx279132_idm_tx_desc, pon_gem_id) == 24);
	static_assert(offsetof(struct zx279132_idm_tx_desc, pon_tcont_qid) == 26);

	eth = devm_kzalloc(dev, sizeof(*eth), GFP_KERNEL);
	if (!eth)
		return -ENOMEM;

	eth->dev = dev;
	eth->is_zx279133 = of_device_is_compatible(dev->of_node, "zte,zx279133-eth");
	platform_set_drvdata(pdev, eth);
	mutex_init(&eth->mdio_lock);
	mutex_init(&eth->spi_lock);
	mutex_init(&eth->spa_lock);
	mutex_init(&eth->xmac_lock);
	mutex_init(&eth->red_lock);
	spin_lock_init(&eth->irq_lock);
	spin_lock_init(&eth->tx_lock);
	hrtimer_setup(&eth->tx_timer, zx279132_tx_timer_fn,
		      CLOCK_MONOTONIC, HRTIMER_MODE_REL);

	ret = of_reserved_mem_device_init(dev);
	if (!ret) {
		ret = devm_add_action_or_reset(dev, zx_rmem_release, dev);
		if (ret)
			return ret;
	} else if (ret != -ENODEV) {
		return ret;
	}

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;

	eth->nppt = devm_platform_ioremap_resource_byname(pdev, "nppt");
	if (IS_ERR(eth->nppt))
		return PTR_ERR(eth->nppt);
	eth->pps = devm_platform_ioremap_resource_byname(pdev, "pps");
	if (IS_ERR(eth->pps))
		return PTR_ERR(eth->pps);
	if (eth->is_zx279133) {
		if (platform_get_resource_byname(pdev, IORESOURCE_MEM, "xpcs")) {
			eth->xpcs = devm_platform_ioremap_resource_byname(pdev, "xpcs");
			if (IS_ERR(eth->xpcs))
				return PTR_ERR(eth->xpcs);
		}
		if (platform_get_resource_byname(pdev, IORESOURCE_MEM, "serdes")) {
			eth->serdes = devm_platform_ioremap_resource_byname(pdev, "serdes");
			if (IS_ERR(eth->serdes))
				return PTR_ERR(eth->serdes);
		}
		if (platform_get_resource_byname(pdev, IORESOURCE_MEM, "ssp0")) {
			eth->ssp0 = devm_platform_ioremap_resource_byname(pdev, "ssp0");
			if (IS_ERR(eth->ssp0))
				return PTR_ERR(eth->ssp0);
		}
	} else {
		eth->xpcs = devm_platform_ioremap_resource_byname(pdev, "xpcs");
		if (IS_ERR(eth->xpcs))
			return PTR_ERR(eth->xpcs);
		eth->serdes = devm_platform_ioremap_resource_byname(pdev, "serdes");
		if (IS_ERR(eth->serdes))
			return PTR_ERR(eth->serdes);
	}
	eth->gephy = devm_platform_ioremap_resource_byname(pdev, "gephy");
	if (IS_ERR(eth->gephy))
		return PTR_ERR(eth->gephy);
	eth->mdio = devm_platform_ioremap_resource_byname(pdev, "mdio");
	if (IS_ERR(eth->mdio))
		return PTR_ERR(eth->mdio);
	eth->topcrm = zx279132_ioremap_shared_byname(pdev, "topcrm");
	if (IS_ERR(eth->topcrm))
		return PTR_ERR(eth->topcrm);

	eth->irq = platform_get_irq(pdev, 0);
	if (eth->irq < 0)
		return eth->irq;

	eth->nr_clks = devm_clk_bulk_get_all_enabled(dev, &eth->clks);
	if (eth->nr_clks < 0)
		return eth->nr_clks;

	eth->tm_clk_rate = 307250000UL;
	for (i = 0; i < eth->nr_clks; i++) {
		if (eth->clks[i].id && !strcmp(eth->clks[i].id, "pon_tm")) {
			unsigned long rate = clk_get_rate(eth->clks[i].clk);

			if (rate)
				eth->tm_clk_rate = rate;
			break;
		}
	}

	ret = zx279132_np_reset_and_init(eth);
	if (ret)
		return ret;

	eth->napi_dev = alloc_netdev_dummy(0);
	if (!eth->napi_dev)
		return -ENOMEM;

	netif_napi_add(eth->napi_dev, &eth->napi, zx279132_napi_poll);

	ret = zx279132_idm_init(eth);
	if (ret)
		goto err_napi;

	for (i = (eth->is_zx279133 ? 0 : 1); i <= 3; i++)
		zx279132_smac_init(eth, i);

	if (eth->is_zx279133) {
		eth->chip201_reset = devm_gpiod_get_optional(dev, "chip201-reset",
							     GPIOD_OUT_LOW);
		if (IS_ERR(eth->chip201_reset)) {
			ret = PTR_ERR(eth->chip201_reset);
			goto err_napi;
		}
		if (eth->ssp0 && eth->xpcs && eth->serdes && eth->chip201_reset) {
			ret = zx279133_chip201_init(eth);
			if (ret) {
				if (zx279133_dt_has_miniolt_port(eth))
					goto err_napi;
				dev_warn(dev, "Chip_201 GPIO expander init failed: %d\n",
					 ret);
			}
		}
	} else if (eth->xpcs && eth->serdes) {
		ret = zx279132_xmac_init(eth, 1);
		if (ret)
			goto err_napi;
	}

	ret = zx279132_mdio_register(eth);
	if (ret)
		goto err_napi;

	napi_enable(&eth->napi);

	ret = devm_request_irq(dev, eth->irq, zx279132_idm_irq, 0,
			       eth->is_zx279133 ? "zx279133-idm" : "zx279132-idm",
			       eth);
	if (ret)
		goto err_napi_disable;

	ret = zx279132_register_ports(eth);
	if (ret)
		goto err_free_irq;

	/* Unmask IDM CPU IRQs and enable SIPC global TX+RX+clk */
	eth->idm_mask_shadow &= ~IDM_CPU_IRQ_MASK;
	idm_w(eth, IDM_INT_MASK, eth->idm_mask_shadow);
	nppt_w(eth, NPPT_SIPC_CTRL, 0x3U);

	mutex_lock(&zx279132_eth_pon_lock);
	zx279132_eth_singleton = eth;
	mutex_unlock(&zx279132_eth_pon_lock);

	ret = zx279132_np_offload_init(eth);
	if (ret)
		dev_warn(dev, "NP hardware offload init failed: %d\n", ret);

	ret = zx279132_woe_init(eth, pdev);
	if (ret && ret != -ENODEV)
		dev_warn(dev, "WOE Wi-Fi offload init failed: %d\n", ret);

	dev_info(dev, "ZX279132 Ethernet initialized (cpu_start_pc=%u)\n",
		 cpu_start_pc);
	return 0;

err_free_irq:
	zx279132_unregister_ports(eth);
	idm_w(eth, IDM_INT_MASK, 0xffffffffU);
	nppt_w(eth, NPPT_SIPC_CTRL, 2U);
	devm_free_irq(dev, eth->irq, eth);
err_napi_disable:
	napi_disable(&eth->napi);
err_napi:
	hrtimer_cancel(&eth->tx_timer);
	zx279132_mac_reset_bits(eth, NPPT_RST_IDM);
	zx279132_cleanup_norm_pool(eth);
	netif_napi_del(&eth->napi);
	free_netdev(eth->napi_dev);
	return ret;
}

static void zx279132_eth_remove(struct platform_device *pdev)
{
	struct zx279132_eth *eth = platform_get_drvdata(pdev);
	u32 slot;

	zx279132_woe_exit(eth);
	zx279132_np_offload_exit(eth);

	mutex_lock(&zx279132_eth_pon_lock);
	if (zx279132_eth_singleton == eth)
		zx279132_eth_singleton = NULL;
	mutex_unlock(&zx279132_eth_pon_lock);

	RCU_INIT_POINTER(eth->pon_ops, NULL);
	synchronize_rcu();
	WRITE_ONCE(eth->pon_priv, NULL);

	idm_w(eth, IDM_INT_MASK, 0xffffffffU);
	nppt_w(eth, NPPT_SIPC_CTRL, 2U);
	devm_free_irq(&pdev->dev, eth->irq, eth);

	hrtimer_cancel(&eth->tx_timer);
	zx279132_unregister_ports(eth);

	napi_disable(&eth->napi);
	netif_napi_del(&eth->napi);
	free_netdev(eth->napi_dev);
	zx279132_mac_reset_bits(eth, NPPT_RST_IDM);
	zx279132_cleanup_norm_pool(eth);

	for (slot = 0; slot < ZX_RING_DESC_DEPTH; slot++) {
		if (eth->tx_dma[slot])
			dma_unmap_single(eth->dev, eth->tx_dma[slot],
					 eth->tx_len[slot], DMA_TO_DEVICE);
		if (eth->tx_skb[slot])
			dev_kfree_skb_any(eth->tx_skb[slot]);
		if (eth->tx_buf[slot])
			kfree(eth->tx_buf[slot]);
	}
}

int zx279132_eth_pon_hw_prepare(void)
{
	struct zx279132_eth *eth;

	mutex_lock(&zx279132_eth_pon_lock);
	eth = zx279132_eth_singleton;
	if (!eth) {
		mutex_unlock(&zx279132_eth_pon_lock);
		return -ENODEV;
	}

	/* Ensure PON/NP subsystem reset bit is deasserted without resetting live NPPT/IDM */
	if (!(nppt_r(eth, NPPT_RST_CTRL) & NPPT_RST_PON_SYS)) {
		set_clr_bits(eth->nppt + NPPT_RST_CTRL, NPPT_RST_PON_SYS, 0);
		udelay(100);
	}
	if (eth->is_zx279133) {
		set_clr_bits(eth->nppt + 0x019c, BIT(0), 0);
		set_clr_bits(eth->nppt + 0x2438, BIT(2), 0);
	}

	mutex_unlock(&zx279132_eth_pon_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279132_eth_pon_hw_prepare);

int zx279132_eth_pon_register(const struct zx279132_pon_np_ops *ops, void *priv)
{
	struct zx279132_eth *eth;

	if (!ops)
		return -EINVAL;

	mutex_lock(&zx279132_eth_pon_lock);
	eth = zx279132_eth_singleton;
	if (!eth) {
		mutex_unlock(&zx279132_eth_pon_lock);
		return -ENODEV;
	}

	WRITE_ONCE(eth->pon_priv, priv);
	rcu_assign_pointer(eth->pon_ops, ops);
	mutex_unlock(&zx279132_eth_pon_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279132_eth_pon_register);

void zx279132_eth_pon_unregister(void *priv)
{
	struct zx279132_eth *eth;

	mutex_lock(&zx279132_eth_pon_lock);
	eth = zx279132_eth_singleton;
	if (!eth || eth->pon_priv != priv) {
		mutex_unlock(&zx279132_eth_pon_lock);
		return;
	}

	RCU_INIT_POINTER(eth->pon_ops, NULL);
	synchronize_rcu();
	WRITE_ONCE(eth->pon_priv, NULL);
	mutex_unlock(&zx279132_eth_pon_lock);
}
EXPORT_SYMBOL_GPL(zx279132_eth_pon_unregister);

int zx279132_eth_pon_xmit_omci(const void *pdu, unsigned int len, u16 gem_id)
{
	struct zx279132_eth *eth = READ_ONCE(zx279132_eth_singleton);
	struct zx279132_idm_tx_desc *desc;
	dma_addr_t dma_addr;
	unsigned int pad_len;
	u16 inflight;
	u32 slot;
	void *buf;

	if (!eth || !pdu || !len || len > 2000U)
		return -EINVAL;

	pad_len = max_t(unsigned int, len, 16U);
	buf = kzalloc(pad_len, GFP_ATOMIC);
	if (!buf)
		return -ENOMEM;
	memcpy(buf, pdu, len);

	if ((u16)(READ_ONCE(eth->tx_prod) - READ_ONCE(eth->tx_cons)) >= 32U)
		zx279132_tx_reclaim(eth, 0);

	dma_addr = dma_map_single(eth->dev, buf, pad_len, DMA_TO_DEVICE);
	if (dma_mapping_error(eth->dev, dma_addr) || upper_32_bits(dma_addr)) {
		if (!dma_mapping_error(eth->dev, dma_addr))
			dma_unmap_single(eth->dev, dma_addr, pad_len,
					 DMA_TO_DEVICE);
		kfree(buf);
		return -EIO;
	}

	spin_lock_bh(&eth->tx_lock);
	inflight = (u16)(eth->tx_prod - eth->tx_cons);
	if (inflight >= ZX_RING_DESC_DEPTH - 8U) {
		zx279132_stop_tx_queues(eth);
		spin_unlock_bh(&eth->tx_lock);
		dma_unmap_single(eth->dev, dma_addr, pad_len, DMA_TO_DEVICE);
		kfree(buf);
		return -EBUSY;
	}

	slot = eth->tx_prod & (ZX_RING_DESC_DEPTH - 1U);
	desc = &eth->tx_rings_va[slot];
	memset(desc, 0, sizeof(*desc));
	desc->buf_pa = cpu_to_le32((u32)dma_addr);
	desc->len_type = cpu_to_le16(((u16)pad_len & 0x3fffU) << 1);
	desc->inport_flags = 0x0fU;
	desc->omci_l3 = 0x01U;
	desc->outport_ctrl = 0x40U;
	desc->pon_gem_id = cpu_to_le16(gem_id);
	desc->pon_tcont_qid = cpu_to_le16(0x0007U);

	eth->tx_skb[slot] = NULL;
	eth->tx_buf[slot] = buf;
	eth->tx_dma[slot] = dma_addr;
	eth->tx_len[slot] = (u16)pad_len;
	eth->tx_ndev[slot] = NULL;
	eth->tx_prod++;

	dma_wmb();
	idm_w(eth, IDM_CPU_TX_DOORBELL, 1U << 17);

	if (eth->tx_prod - eth->tx_cons >= ZX_RING_DESC_DEPTH - 8U)
		zx279132_stop_tx_queues(eth);

	if (!hrtimer_active(&eth->tx_timer))
		hrtimer_start(&eth->tx_timer, ns_to_ktime(ZX_TX_TIMER_NS),
			      HRTIMER_MODE_REL);

	spin_unlock_bh(&eth->tx_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279132_eth_pon_xmit_omci);

int zx279132_eth_pon_xmit_data(struct sk_buff *skb, u8 tcont, u8 queue,
			       u16 gem_id, bool unicast, bool xmit_more)
{
	struct zx279132_eth *eth = READ_ONCE(zx279132_eth_singleton);
	struct zx279132_idm_tx_desc *desc;
	dma_addr_t dma_addr;
	unsigned int tx_len;
	u16 inflight;
	u32 slot;

	(void)unicast;
	(void)xmit_more;

	if (!eth) {
		if (skb)
			dev_kfree_skb_any(skb);
		return -ENODEV;
	}
	if (!skb)
		return -EINVAL;
	if (skb->len > 2000U) {
		dev_kfree_skb_any(skb);
		return -EMSGSIZE;
	}

	if ((u16)(READ_ONCE(eth->tx_prod) - READ_ONCE(eth->tx_cons)) >= 32U)
		zx279132_tx_reclaim(eth, 0);

	if (unlikely((u16)(READ_ONCE(eth->tx_prod) -
			   READ_ONCE(eth->tx_cons)) >= ZX_TX_MAX_INFLIGHT)) {
		spin_lock_bh(&eth->tx_lock);
		if ((u16)(eth->tx_prod - eth->tx_cons) >= ZX_TX_MAX_INFLIGHT) {
			zx279132_stop_tx_queues(eth);
			spin_unlock_bh(&eth->tx_lock);
			return -EBUSY;
		}
		spin_unlock_bh(&eth->tx_lock);
	}

	skb = skb_share_check(skb, GFP_ATOMIC);
	if (!skb)
		return -ENOMEM;

	if (skb_linearize(skb)) {
		dev_kfree_skb_any(skb);
		return -ENOMEM;
	}

	if (skb_put_padto(skb, ETH_ZLEN))
		return -ENOMEM;

	/* Hardware (SMCT pon_crc_en=1 + PPU PC=0x14 +4) appends PON Ethernet FCS */
	tx_len = skb->len;
	dma_addr = dma_map_single(eth->dev, skb->data, tx_len, DMA_TO_DEVICE);
	if (dma_mapping_error(eth->dev, dma_addr) || upper_32_bits(dma_addr)) {
		if (!dma_mapping_error(eth->dev, dma_addr))
			dma_unmap_single(eth->dev, dma_addr, tx_len,
					 DMA_TO_DEVICE);
		dev_kfree_skb_any(skb);
		return -EIO;
	}

	spin_lock_bh(&eth->tx_lock);
	inflight = (u16)(eth->tx_prod - eth->tx_cons);
	if (inflight >= ZX_TX_MAX_INFLIGHT) {
		zx279132_stop_tx_queues(eth);
		spin_unlock_bh(&eth->tx_lock);
		dma_unmap_single(eth->dev, dma_addr, tx_len, DMA_TO_DEVICE);
		dev_kfree_skb_any(skb);
		return -ENOSPC;
	}

	slot = eth->tx_prod & (ZX_RING_DESC_DEPTH - 1U);
	desc = &eth->tx_rings_va[slot];
	memset(desc, 0, sizeof(*desc));
	desc->buf_pa = cpu_to_le32((u32)dma_addr);
	desc->len_type = cpu_to_le16(((u16)tx_len & 0x3fffU) << 1);
	desc->inport_flags = 0x0fU;
	desc->outport_ctrl = 0x40U;
	desc->pon_gem_id = cpu_to_le16(gem_id);
	desc->pon_tcont_qid = cpu_to_le16(0x0800U |
					  ((((u16)tcont << 3) | (queue & 0x7U)) &
					   0x1ffU));

	eth->tx_skb[slot] = skb;
	eth->tx_buf[slot] = NULL;
	eth->tx_dma[slot] = dma_addr;
	eth->tx_len[slot] = (u16)tx_len;
	eth->tx_ndev[slot] = NULL;
	eth->tx_prod++;

	dma_wmb();
	idm_w(eth, IDM_CPU_TX_DOORBELL, 1U << 17);

	if ((u16)(eth->tx_prod - eth->tx_cons) >= ZX_TX_MAX_INFLIGHT)
		zx279132_stop_tx_queues(eth);

	if (!hrtimer_active(&eth->tx_timer))
		hrtimer_start(&eth->tx_timer, ns_to_ktime(ZX_TX_TIMER_NS),
			      HRTIMER_MODE_REL);

	spin_unlock_bh(&eth->tx_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279132_eth_pon_xmit_data);

int zx279132_eth_pon_setup_tc(struct net_device *dev, enum tc_setup_type type,
			      void *type_data)
{
	return zx279132_eth_setup_tc(dev, type, type_data);
}
EXPORT_SYMBOL_GPL(zx279132_eth_pon_setup_tc);

void zx279132_eth_pon_offload_flush(void)
{
	zx279132_np_offload_flush_all(READ_ONCE(zx279132_eth_singleton));
}
EXPORT_SYMBOL_GPL(zx279132_eth_pon_offload_flush);

u32 zx279132_eth_nppt_read(u32 off)
{
	struct zx279132_eth *eth = READ_ONCE(zx279132_eth_singleton);

	return eth ? nppt_r(eth, off) : 0;
}
EXPORT_SYMBOL_GPL(zx279132_eth_nppt_read);

static const struct of_device_id zx279132_eth_of_match[] = {
	{ .compatible = "zte,zx279132-eth" },
	{ .compatible = "zte,zx279133-eth" },
	{ }
};
MODULE_DEVICE_TABLE(of, zx279132_eth_of_match);

static struct platform_driver zx279132_eth_driver = {
	.probe = zx279132_eth_probe,
	.remove = zx279132_eth_remove,
	.driver = {
		.name = "zx279132-eth",
		.of_match_table = zx279132_eth_of_match,
	},
};
module_platform_driver(zx279132_eth_driver);

MODULE_DESCRIPTION("ZTE ZX279132 Ethernet Driver");
MODULE_LICENSE("GPL");
