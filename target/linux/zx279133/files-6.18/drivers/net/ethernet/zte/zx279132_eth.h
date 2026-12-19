/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __ZX279132_ETH_H
#define __ZX279132_ETH_H

#include <linux/atomic.h>
#include <linux/clk.h>
#include <linux/etherdevice.h>
#include <linux/gpio/driver.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/mii.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/phy.h>
#include <linux/spinlock.h>
#include <linux/types.h>
#include <linux/workqueue.h>

enum tc_setup_type;

#define ZX_PPU_PC_CPU_TX	0x0000U
#define ZX_PPU_PC_CPU_RX	0x002cU
#define ZX_PPU_PC_FAST_L3	0x0040U

struct zx279132_ppu_insn {
	u32 hi;
	u32 lo;
};

struct zx279132_np_offload;
struct zx279132_woe;
struct page_pool;
struct platform_device;
struct dentry;

#define ZX_NR_PORTS		4
#define ZX_MAX_NP_PORTS		64

/* IDM / BP geometry (matches U-Boot & vendor hardware) */
#define ZX_BP_RING_DEPTH	4096U
#define ZX_BP_NORM_CNT		3840U
#define ZX_BP_JUMBO_CNT		128U
#define ZX_BP_NORM_STRIDE	0x0900U
#define ZX_BP_JUMBO_STRIDE	0x3f00U
#define ZX_RX_HEADROOM		0x40U
#define ZX_BP_NORM_MAX_LEN	(ZX_BP_NORM_STRIDE - ZX_RX_HEADROOM)

#define ZX_WIFI_SPORT_BASE	32U
#define ZX_WIFI_MAX_SLOTS	16U
#define ZX_WIFI_TRAP_CODE	0x64U
#define ZX_WIFI_TAG_MAGIC	0x6400U
#define ZX_WIFI_IDM_QID		0x193U

#define ZX_TX_QUEUES		4U
#define ZX_RX_QUEUES		24U
#define ZX_RING_DESC_DEPTH	1024U
#define ZX_TX_MAX_INFLIGHT	256U
#define ZX_TX_WAKE_THRESH	192U

#define ZX_TX_TIMER_NS		(250U * NSEC_PER_USEC)

/* NPPT offsets */
#define NPPT_GREG_INIT_STAT	0x0080
#define NPPT_SIPC_CTRL		0x04000
#define NPPT_SPA_CTRL		0x08054
#define NPPT_SPA_STAT		0x08058
#define NPPT_SPA_DATA		0x0805c
#define NPPT_SPA_LOCAL_MAC_LO	0x08300
#define NPPT_SPA_LOCAL_MAC_HI	0x08304
#define NPPT_TM_RED_CMD		0x20014
#define NPPT_TM_RED_STAT	0x20018
#define NPPT_TM_RED_D0		0x2001c
#define NPPT_TM_RED_D1		0x20020
#define NPPT_TM_RED_D2		0x20024
#define NPPT_TM_RED_D3		0x20028
#define NPPT_QMG_CTRL		0x24000
#define NPPT_QMG_STAT		0x24004
#define NPPT_TM_SSCH_CTRL	0x2c000
#define NPPT_TM_SSCH_CLK_FREQ	0x2c004
#define NPPT_TM_SSCH_IND_CMD	0x2c014
#define NPPT_TM_SSCH_IND_STAT	0x2c018
#define NPPT_TM_SSCH_IND_DATA	0x2c01c
#define NPPT_TM_SSCH_AGE_CFG0	0x2c024
#define NPPT_TM_SSCH_AGE_CFG1	0x2c028
#define NPPT_TM_SSCH_Q_EN	0x2c064
#define NPPT_SOPC_XMAC0_ACK_ST	0x342a4
#define NPPT_SOPC_XMAC0_SEND_EN	0x342c0
#define NPPT_SOPC_HALF_MODE	0x343f0
#define NPPT_SMAC_BASE(m)	(0x40000U * ((m) + 1U))
#define NPPT_XMAC0_BASE		0x140000U
#define NPPT_WOE0_BASE		0x200000U
#define NPPT_WOE1_BASE		0x240000U
#define NPPT_IDM_BASE		0x280000U
#define NPPT_RST_CTRL		0x2c0004U
#define NPPT_RST_WOE0		BIT(24)
#define NPPT_RST_WOE1		BIT(26)
#define NPPT_RST_IDM		BIT(29)
#define NPPT_RST_PON_SYS	BIT(31)

/* IDM registers (relative to nppt + NPPT_IDM_BASE) */
#define IDM_CTRL		0x000
#define IDM_TX_RING_PA		0x004
#define IDM_RX_RING_PA		0x008
#define IDM_RING_CFG		0x00c
#define IDM_INT_STAT		0x03c
#define IDM_INT_MASK		0x040
#define IDM_INT_ROUTE_CPU	0x044
#define IDM_CPU_TX_DOORBELL	0x080
#define IDM_CPU_TX_DONE		0x084
#define IDM_CPU_RX_ACK		0x088
#define IDM_RX_CNT_BASE		0x0c4
#define IDM_BP_ADD		0x100
#define IDM_NORM_BP_RING_PA	0x104
#define IDM_JUMBO_BP_RING_PA	0x108
#define IDM_NORM_BP_FREE	0x120
#define IDM_RX_HEADROOM		0x124
#define IDM_JUMBO_BP_FREE	0x12c

#define IDM_CPU_IRQ_MASK	0x00ffffffU

/* MDIO registers */
#define MDIO_WDATA		0x04
#define MDIO_RDATA		0x08
#define MDIO_ADDR		0x0c
#define MDIO_STAT		0x10
#define MDIO_CMD		0x14

/* RTL822x / RTL8221B-VB SerDes mode (MMD 0x1e reg 0x7580 & 0x1f) */
#define ZX_RTL822X_SDS_SGMII		0x02
#define ZX_RTL822X_SDS_HISGMII		0x12
#define ZX_RTL822X_SDS_2500BASEX	0x16
#define ZX_RTL822X_SDS_IDLE		0x1f

struct zx279132_idm_tx_desc {
	__le32 buf_pa;		/* +0 */
	__le16 len_type;	/* +4: ((pkt_len & 0x3fff) << 1) */
	u8 offset;		/* +6 */
	u8 inport_flags;	/* +7: 0x0f */
	u8 omci_l3;		/* +8: BIT(0) = OMCI packet */
	u8 l4_offset;		/* +9 */
	u8 outport_ctrl;	/* +10: 0x40 | (np_port & 0x3f) */
	u8 rsvd0[9];		/* +11..19 */
	__le32 omci_ctrl;	/* +20: 0x04000000 for OMCI */
	__le16 pon_gem_id;	/* +24: XGEM/GEM port ID */
	__le16 pon_tcont_qid;	/* +26: 0x0800 | (((tcont << 3) | (pbit & 7)) & 0x1ff) */
	u8 rsvd1[4];		/* +28..31 */
} __packed;

struct zx279132_idm_rx_desc {
	__le32 buf_pa;
	__le16 len_flags;
	u8 sport_flags;
	u8 out_flags;
	u8 extra[24];
} __packed;

struct zx279132_eth;

struct zx279132_port {
	struct zx279132_eth *eth;
	struct net_device *ndev;
	struct device_node *phy_np;
	phy_interface_t phy_mode;
	u32 port_idx;
	u8 np_port;
	u8 mac_id;
	bool is_xmac;
	u16 miniolt_tpid;

	int link;
	int speed;
	int duplex;

	int cur_sds_mode;
	int cur_xmac_speed;
	int cur_xmac_duplex;
	bool sgmii_force_no_an;
	bool xmac_pcs_up;
	u8 xmac_pcs_fail_cnt;
	struct delayed_work xmac_pcs_work;

	struct u64_stats_sync syncp;
	u64 rx_packets;
	u64 rx_bytes;
	u64 tx_packets;
	u64 tx_bytes;
	u64 tx_dropped;
	u64 rx_dropped;

	atomic64_t hw_rx_packets;
	atomic64_t hw_rx_bytes;
	atomic64_t hw_tx_packets;
	atomic64_t hw_tx_bytes;
};

struct zx279132_eth {
	struct device *dev;
	struct net_device *napi_dev;
	struct napi_struct napi;
	struct hrtimer tx_timer;
	struct mii_bus *mii;
	struct gpio_desc *phy_reset;
	struct gpio_desc *chip201_reset;
	bool is_zx279133;
	bool has_chip201;
	struct gpio_chip chip201_gc;

	void __iomem *nppt;
	void __iomem *pps;
	void __iomem *xpcs;
	void __iomem *serdes;
	void __iomem *gephy;
	void __iomem *mdio;
	void __iomem *ssp0;
	void __iomem *topcrm;

	struct clk_bulk_data *clks;
	int nr_clks;
	unsigned long tm_clk_rate;
	int irq;

	struct mutex mdio_lock;
	struct mutex spi_lock;
	struct mutex spa_lock;
	struct mutex xmac_lock;
	struct mutex red_lock;
	spinlock_t irq_lock;
	spinlock_t tx_lock;
	u32 idm_mask_shadow;

	/* Coherent DMA rings & pools (< 4 GiB) */
	__be32 *norm_bp_va;
	dma_addr_t norm_bp_pa;
	u32 norm_wr_idx;

	__be32 *jumbo_bp_va;
	dma_addr_t jumbo_bp_pa;
	u32 jumbo_wr_idx;

	struct page_pool *norm_page_pool;
	unsigned long *norm_in_hw;

	void *jumbo_pool_va;
	dma_addr_t jumbo_pool_pa;
	size_t jumbo_pool_size;
	bool jumbo_pool_cached;

	struct zx279132_idm_tx_desc *tx_rings_va;
	dma_addr_t tx_rings_pa;
	size_t tx_rings_size;

	struct zx279132_idm_rx_desc *rx_rings_va;
	dma_addr_t rx_rings_pa;
	size_t rx_rings_size;

	u16 rx_idx[ZX_RX_QUEUES];

	struct sk_buff *tx_skb[ZX_RING_DESC_DEPTH];
	void *tx_buf[ZX_RING_DESC_DEPTH];
	dma_addr_t tx_dma[ZX_RING_DESC_DEPTH];
	u16 tx_len[ZX_RING_DESC_DEPTH];
	struct net_device *tx_ndev[ZX_RING_DESC_DEPTH];
	u16 tx_prod;
	u16 tx_cons;
	u16 tx_hw_done_last;

	const struct zx279132_pon_np_ops __rcu *pon_ops;
	void *pon_priv;

	struct zx279132_port *ports[ZX_NR_PORTS];
	struct net_device *np_port_to_ndev[ZX_MAX_NP_PORTS];
	int nr_ports;
	struct net_device __rcu *wifi_devs[ZX_WIFI_MAX_SLOTS];
	u8 wifi_slot_band[ZX_WIFI_MAX_SLOTS];
	atomic64_t wifi_fast_pkts;
	atomic64_t wifi_fast_bytes;
	atomic64_t wifi_fast_drops;
	atomic64_t wifi_band_pkts[2];
	atomic64_t wifi_band_bytes[2];
	struct zx279132_np_offload *offload;
	struct zx279132_woe *woe;
};

struct zx279132_eth *zx279132_eth_get_singleton(void);
void zx279132_eth_set_wifi_dev(struct zx279132_eth *eth, u8 slot,
			       struct net_device *dev, u8 band);
int zx279132_ppu_load_program(struct zx279132_eth *eth, u32 start_pc,
			      const struct zx279132_ppu_insn *insns,
			      size_t count);
int zx279132_spa_set_offload_active(struct zx279132_eth *eth, bool active);
int zx279132_tm_red_set_drop(struct zx279132_eth *eth, u32 qid, bool drop_all);
int zx279132_np_offload_init(struct zx279132_eth *eth);
void zx279132_np_offload_exit(struct zx279132_eth *eth);
struct dentry *zx279132_np_offload_get_dbg_dir(struct zx279132_eth *eth);
int zx279132_eth_setup_tc(struct net_device *ndev, enum tc_setup_type type,
			  void *type_data);
void zx279132_np_offload_flush_all(struct zx279132_eth *eth);
void zx279132_np_offload_flush_port(struct zx279132_eth *eth, u8 np_port);
int zx279132_woe_init(struct zx279132_eth *eth, struct platform_device *pdev);
void zx279132_woe_exit(struct zx279132_eth *eth);

#endif /* __ZX279132_ETH_H */
