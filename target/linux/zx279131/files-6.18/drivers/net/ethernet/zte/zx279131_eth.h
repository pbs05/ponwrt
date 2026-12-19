/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __ZX279131_ETH_H
#define __ZX279131_ETH_H

#include <linux/clk.h>
#include <linux/etherdevice.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/mii.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/phy.h>
#include <linux/spinlock.h>
#include <linux/types.h>
#include <linux/workqueue.h>
#include <linux/zx279131_pon_pp.h>
#include <net/page_pool/helpers.h>

#define ZX_NR_PORTS		4
#define ZX_BP_NORMAL_NUM	12288
#define ZX_BP_JUMBO_NUM		512
#define ZX_BP_STRIDE		0x800
#define ZX_PKT_HEADROOM		0x10
#define ZX_RX_RING_DEPTH	4096
#define ZX_TX_RING_DEPTH	1024

#define ZX_TX_RECLAIM_THRESH	32
#define ZX_TX_STOP_THRESH	512
#define ZX_TX_WAKE_THRESH	384
#define ZX_TX_TIMER_NS		(200 * NSEC_PER_USEC)

/* PP registers (relative to pp_base = 0x18000000) */
#define PP_BP_TBL0_PA		0x00e8
#define PP_BP_TBL1_PA		0x00ec
#define PP_RX_RING_PA		0x00f0
#define PP_BP_POOL0_PA		0x00f4
#define PP_BP_POOL1_PA		0x00f8
#define PP_BP_STRIDE_REG	0x00fc
#define PP_INT_STAT		0x0100
#define PP_INT_MASK		0x0104

#define PP_CLA_CFG0		0x4048
#define PP_CLA_CFG1		0x404c
#define PP_CLA_CFG2		0x4050
#define PP_CLA_HASH_POLY	0x4058
#define PP_CLA_TCP_CTRL		0x4088
#define PP_CLA_TTL_CFG		0x4088	/* [9:4]=tcp_mask, [3:2]=tcp_ctrl_act, [1:0]=ttl_over_act */
#define PP_CLA_EN		0x408c
#define PP_CLA_OTH_IDX		0x408c	/* [1:0]=oth_l3_pkt_act: 0=fwd, 1=trap, 2=drop */
#define PP_CLA_HASH_POLY1	0x40e4
#define PP_CLA_OMCI_Q		0x4134
#define PP_CLA_OUTSPACE		0x4174	/* 0=internal SRAM only */
#define PP_CLA_CACHE_SEL	0x4178
#define PP_CLA_FLOW_STA_CFG	0x41d8
#define PP_CLA_UP_FWD_CNT	0x430c
#define PP_CLA_UP_TRAP_CNT	0x4310
#define PP_CLA_UP_DROP_CNT	0x4314
#define PP_CLA_DN_FWD_CNT	0x4318
#define PP_CLA_DN_TRAP_CNT	0x4320
#define PP_CLA_DN_DROP_CNT	0x4324
#define PP_CLA_RW_CMD		0x4334
#define PP_CLA_RW_STAT		0x4338
#define PP_CLA_RW_DATA(i)	(0x433c + ((i) * 4))

#define PP_RED_BUSY		0xc018
#define PP_RED_CMD		0xc014
#define PP_RED_P0		0xc01c
#define PP_RED_P1		0xc020
#define PP_RED_P2		0xc024
#define PP_RED_P3		0xc028
#define PP_RX_REL_BUSY		0xc064
#define PP_RX_REL_CMD		0xc068

#define PP_BMU_EN		0x10000
#define PP_BMU_CFG0		0x10004
#define PP_BMU_CFG1		0x10008
#define PP_BMU_ALLOC_RES	0x1000c
#define PP_BMU_FREE_CMD		0x10010
#define PP_BMU_ALLOC_KICK	0x10014
#define PP_BMU_CFG48		0x10048
#define PP_BMU_CFG4C		0x1004c
#define PP_BMU_LIMIT0		0x10058
#define PP_BMU_LIMIT1		0x1005c
#define PP_BMU_FREE_CNT0	0x10080
#define PP_BMU_FREE_CREDIT	0x100dc

#define PP_DMA_CFG		0x18000
#define PP_DMA_CFG04		0x18004
#define PP_DMA_INT_EN		0x18010
#define PP_DMA_CFG20		0x18020
#define PP_DMA_CFG24		0x18024
#define PP_DMA_CFG28		0x18028
#define PP_DMA_CFG2C		0x1802c
#define PP_DMA_CFG30		0x18030
#define PP_DMA_CFG34		0x18034
#define PP_DMA_CFG3C		0x1803c
#define PP_DMA_TX0_PA		0x18050
#define PP_DMA_TX0_KICK		0x18054
#define PP_DMA_TX0_DONE		0x18058
#define PP_DMA_TX1_PA		0x18060
#define PP_DMA_TX1_KICK		0x18064
#define PP_DMA_TX1_DONE		0x18068
#define PP_DMA_RX_CNT(q)	(0x18100 + ((q) * 4))

#define PP_UOPC_BASE		0x20000
#define PP_DOPC_BASE		0x28000

/* SW registers (relative to sw_base = 0x1a000000) */
#define SW_INT_MASK		0x00004
#define SW_CFG48		0x00048
#define SW_SMAC_MODE(p)		(0x00060 + ((p) * 4))
#define IDM_CTRL		(0x08000U + 0x00U)
#define IDM_TX_BASE		(0x08000U + 0x04U)
#define IDM_RX_BASE		(0x08000U + 0x08U)
#define IDM_RING_NUM		(0x08000U + 0x0cU)
#define IDM_CFG10		(0x08000U + 0x10U)
#define IDM_CFG18		(0x08000U + 0x18U)
#define IDM_TIMEOUT		(0x08000U + 0x1cU)
#define IDM_INT_STAT		(0x08000U + 0x20U)
#define IDM_INT_MASK		(0x08000U + 0x24U)
#define IDM_TX_DOORBELL		(0x08000U + 0x40U)
#define IDM_TX_DONE		(0x08000U + 0x44U)
#define IDM_RX_DOORBELL		(0x08000U + 0x48U)
#define IDM_RX_READY		(0x08000U + 0x4cU)
#define IDM_INT_RX		BIT(0)
#define IDM_INT_TX		BIT(2)

#define ZX_IDM_WIFI_SLOTS	16
#define ZX_IDM_RX_RING_DEPTH	2048
#define ZX_IDM_TX_RING_DEPTH	1024
#define ZX_IDM_BUF_SIZE		2048
#define ZX_IDM_HEADROOM		192
#define ZX_IDM_TX_MIN_LEN	33
#define ZX_IDM_TX_TIMER_NS	(1000 * NSEC_PER_USEC)
#define SW_SIPC_CFG		0x0c000
#define SW_SPA_CFG0		0x14000
#define SW_SPA_CFG1		0x14004
#define SW_SPA_CFG2		0x14008
#define SW_BRG_EN		0x1c004
#define SW_BRG_CFG8		0x1c008
#define SW_BRG_CFG14		0x1c014
#define SW_BRG_CFG1C		0x1c01c
#define SW_BRG_CFG50		0x1c050
#define SW_BRG_AGING		0x1c188
#define SW_BRG_CFG1C0		0x1c1c0
#define SW_BRG_CFG1C4		0x1c1c4
#define SW_BRG_CFG2C0		0x1c2c0
#define SW_BRG_CFG300		0x1c300
#define SW_BRG_CFG304		0x1c304
#define SW_BRG_CFG340		0x1c340
#define SW_BRG_CFG344		0x1c344
#define SW_BRG_CFG380		0x1c380
#define SW_BRG_ISOLATE(p)	(0x1c3c0 + ((p) * 4))
#define SW_BRG_CFG63C		0x1c63c
#define SW_SQMG_RAM_CMD		0x20014
#define SW_SQMG_RAM_STAT	0x20018
#define SW_SQMG_RAM_D0		0x2001c
#define SW_SQMG_RAM_D1		0x20020
#define SW_SQMG_RAM_D2		0x20024
#define SW_SQMG_CFG34		0x20034
#define SW_SQMG_CFG38		0x20038
#define SW_SQMG_CFG40		0x20040
#define SW_SQMG_CFG44		0x20044
#define SW_SQMG_CFG6C		0x2006c
#define SW_SMAC_ACK_ST(p)	(0x28294 + ((p) * 4))
#define SW_SMAC_ACK_WR(p)	(0x282a8 + ((p) * 4))
#define SW_SMAC_HALF_MODE	0x283f0
#define SW_SMAC_PORT(p)		(0x40000 + ((p) * 0x40000))
#define SW_MAC_RST		0x2c0004

/* MDIO registers (relative to mdio_base = 0x14f01000) */
#define MDIO_WDATA		0x04
#define MDIO_RDATA		0x08
#define MDIO_STAT		0x10
#define MDIO_CMD		0x14

struct zx_pp_rx_desc {
	u32 w0;
	u32 w1;
	u32 w2;
	u32 w3;
};

struct zx_pp_tx_desc {
	u32 w0;
	u32 w1;
	u32 w2;
	u32 w3;
	u32 w4;
	u32 w5;
	u32 w6;
	u32 w7;
};

struct zx_idm_rx_desc {
	__le32 buf_pa;
	__le16 len;
	u8 ssid;
	u8 idm;
	__le32 rsvd[2];
} __packed;

struct zx_idm_tx_desc {
	__le32 buf_pa;
	__le32 info;
	__le32 rsvd[2];
} __packed;

struct zx_eth;
struct zx_pp_offload;

struct zx_port {
	struct zx_eth *eth;
	struct net_device *ndev;
	int port; /* 0..3 -> lan1..lan4 (BRG port 1..4) */
	int speed;
	u8 duplex;
};

struct zx_eth {
	struct device *dev;
	struct net_device *napi_dev;
	struct zx_port *ports[ZX_NR_PORTS];
	struct napi_struct napi;
	struct mii_bus *mii;
	struct delayed_work phy_work;
	struct hrtimer tx_timer;

	void __iomem *pp;
	void __iomem *sw;
	void __iomem *mdio;
	void __iomem *topcrm;
	void __iomem *efuse;
	void __iomem *pon;
	struct clk *mdio_wclk;
	struct clk *mdio_pclk;

	void *pool0_va;
	phys_addr_t pool0_pa;
	size_t pool_size;

	void *rings_va;
	phys_addr_t rings_pa;
	size_t rings_size;

	void *rx_rings_va;
	phys_addr_t rx_rings_pa;
	struct zx_pp_tx_desc *tx0_va;
	phys_addr_t tx0_pa;
	struct zx_pp_tx_desc *tx1_va;
	phys_addr_t tx1_pa;
	__be16 *bp_tbl0_va;
	phys_addr_t bp_tbl0_pa;
	__be16 *bp_tbl1_va;
	phys_addr_t bp_tbl1_pa;

	u32 rx_idx[16];
	u32 tx0_idx;
	u32 tx0_inflight;
	u32 tx1_idx;
	u32 tx1_inflight;
	bool tx0_stopped;
	bool tx1_stopped;
	bool tx0_pending_kick;
	bool tx1_pending_kick;
	u32 bmu_credit;
	int irq;
	int open_cnt;

	const struct zx279131_pon_pp_ops __rcu *pon_ops;
	void *pon_priv;
	bool pon_rx_enabled;

	struct zx_pp_offload *offload;

	/* IDM dual-channel DMA engine for hardware Wi-Fi offload */
	int idm_irq;
	bool idm_ready;
	struct net_device *idm_napi_dev;
	struct napi_struct idm_napi;
	struct hrtimer idm_tx_timer;
	spinlock_t idm_tx_lock;
	struct zx_idm_rx_desc *idm_rx_ring;
	dma_addr_t idm_rx_pa;
	struct zx_idm_tx_desc *idm_tx_ring;
	dma_addr_t idm_tx_pa;
	struct page_pool *idm_pool;
	struct page **idm_rx_page;
	dma_addr_t *idm_rx_dma;
	struct sk_buff **idm_tx_skb;
	dma_addr_t *idm_tx_dma;
	u16 *idm_tx_len;
	u8 *idm_tx_mapped;
	u32 idm_rx_cons;
	u32 idm_tx_prod;
	u32 idm_tx_cons;
	u32 idm_tx_inflight;
	struct net_device __rcu *idm_wifi_devs[ZX_IDM_WIFI_SLOTS];
	atomic64_t idm_rx_pkts;
	atomic64_t idm_rx_bytes;
	atomic64_t idm_rx_drops;
	atomic64_t idm_rx_unmapped;
	atomic64_t idm_tx_pkts;
	atomic64_t idm_tx_bytes;
	atomic64_t idm_tx_drops;

	int phy_addr[ZX_NR_PORTS];
	int phy_state[ZX_NR_PORTS];
	u32 smac_cfg[ZX_NR_PORTS];

	spinlock_t tx_lock;
	spinlock_t bmu_lock;
	struct mutex mdio_lock;
	struct mutex open_lock;
};

static inline u32 pp_r(struct zx_eth *eth, u32 off)
{
	return readl(eth->pp + off);
}

static inline void pp_w(struct zx_eth *eth, u32 off, u32 val)
{
	writel(val, eth->pp + off);
}

static inline u32 sw_r(struct zx_eth *eth, u32 off)
{
	return readl(eth->sw + off);
}

static inline void sw_w(struct zx_eth *eth, u32 off, u32 val)
{
	writel(val, eth->sw + off);
}

struct zx_eth *zx279131_eth_get_singleton(void);

int zx279131_pp_offload_init(struct zx_eth *eth);
void zx279131_pp_offload_exit(struct zx_eth *eth);
void zx279131_pp_offload_flush_dev(struct zx_eth *eth, struct net_device *ndev);
void zx279131_pp_offload_flush_all(struct zx_eth *eth);
int zx279131_pp_setup_tc(struct net_device *ndev, enum tc_setup_type type,
			 void *type_data);
int zx279131_idm_xmit(struct zx_eth *eth, struct sk_buff *skb, u8 chan,
		      u8 ssid);
void zx279131_idm_set_wifi_dev(struct zx_eth *eth, u8 slot,
			       struct net_device *dev);

#endif /* __ZX279131_ETH_H */
