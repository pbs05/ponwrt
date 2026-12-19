// SPDX-License-Identifier: GPL-2.0-only
/*
 * ZTE ZX279132 / ZX279133 Wi-Fi Offload Engine (WOE v1 & WOE v2)
 * Bridges NP PPU Hardware Fastpath with upstream MT7916 (mt76).
 */

#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/soc/zte/zx279132_woe.h>
#include <linux/spinlock.h>

#include "zx279132_eth.h"

static bool woe_enable = true;
module_param(woe_enable, bool, 0444);
MODULE_PARM_DESC(woe_enable,
		 "Enable direct hardware WOE Wi-Fi TX (default: true)");

/* ---------- ZX279132 WOE v1 MMIO register offsets ---------- */
#define WOE_CTRL			0x0000U
#define WOE_TX_TRIGGERQ_WR_ADDR		0x0044U
#define WOE_NP_SECTIONS_LEN		0x0080U
#define WOE_TXD_LEN			0x0084U
#define WOE_DMAD_CFG			0x0088U
#define WOE_TX_CPU_DMAD_PRI		0x008cU
#define WOE_TX_EXTDMAD_RD_TIMEOUT	0x009cU
#define WOE_DEFAULT_TXD(i)		(0x00c0U + ((i) * 4U))
#define WOE_DEFAULT_DMAD(i)		(0x0140U + ((i) * 4U))
#define WOE_NP_SECTION_MAP(k)		(0x0180U + ((k) * 4U))
#define WOE_PAYLOAD_LEN_LOC		0x0240U
#define WOE_PAYLOAD_ADDR_LOC		0x0280U
#define WOE_TOKEN_LOC			0x0284U
#define WOE_SDP0_LOC			0x02c0U
#define WOE_SDP1_LOC			0x02c4U

#define WOE_TX_BUF_RING_BASE		0x0300U
#define WOE_TX_BUF_RING_WR		0x0304U
#define WOE_TX_BUF_RING_RD		0x0308U
#define WOE_TX_BUF_RING_DEPTH		0x030cU

#define WOE_TX_TOKEN_RING_BASE		0x0314U
#define WOE_TX_TOKEN_RING_WR		0x0318U
#define WOE_TX_TOKEN_RING_RD		0x031cU
#define WOE_TX_TOKEN_RING_DEPTH		0x0320U

#define WOE_TX_TXD_RING_BASE		0x0328U
#define WOE_TX_TXD_RING_WR		0x032cU
#define WOE_TX_TXD_RING_RD		0x0330U
#define WOE_TX_TXD_RING_DEPTH		0x0334U

#define WOE_TX_CPU_DMAD_RD_ACK		0x0338U
#define WOE_TX_CPU_DMAD_BASE		0x033cU
#define WOE_TX_CPU_DMAD_WR		0x0340U
#define WOE_TX_CPU_DMAD_RD		0x0344U
#define WOE_TX_CPU_DMAD_DEPTH		0x0348U

#define WOE_TX_WIFI_DMAD_BASE		0x0350U
#define WOE_TX_WIFI_DMAD_WR		0x0354U
#define WOE_TX_WIFI_DMAD_RD		0x0358U
#define WOE_TX_WIFI_DMAD_DEPTH		0x035cU
#define WOE_TX_WIFI_DMAD_CPU_WR		0x0360U

#define WOE_TX_EXT_DMAD_BASE		0x0368U
#define WOE_TX_EXT_DMAD_WR		0x036cU
#define WOE_TX_EXT_DMAD_RD		0x0370U
#define WOE_TX_EXT_DMAD_DEPTH		0x0374U

#define WOE_TX_TRIGGER_THD		0x0380U
#define WOE_TX_TRIGGER_TIMEOUT_THD	0x03b4U
#define WOE_TX_MODE_INT_CFG		0x03c0U
#define WOE_TX_INT_STATUS		0x03c4U
#define WOE_TX_PAYLOAD_SIZE		0x0400U
#define WOE_RESET_TX_PTRS		0x04c0U
#define WOE_TX_INVALID_SIGN		0x0508U
#define WOE_RING_PTR_MODE		0x07ccU
#define WOE_SER_IDLE_STAT		0x0900U

/* ---------- ZX279133 WOE v2 Unified NPPT & MMIO offsets ---------- */
#define NPPT_WOE2_BASE			0x204000U
#define NPPT_CLK_GATE_CTRL		0x2c0000U
#define NPPT_WOE_GLB_EXT_MODE		0x018cU
#define NPPT_WOE_GLB_DESC_MODE		0x0190U
#define NPPT_WOE_GLB_RING_BAND_MAP	0x0194U
#define NPPT_WOE_GLB_BAND_DROP_EN	0x0198U
/* Relative to eth->nppt */
#define NPPT_TM_RED_SH_MAX1		0x020088U
#define NPPT_TM_WSCH_CTRL		0x02c400U
#define NPPT_TM_WSCH_SPEND_BYTE		0x02c440U

/* Relative to eth->nppt + NPPT_IDM_BASE */
#define IDM_WOE_BP_RING_DEPTH(b)	(0x440U + ((b) * 4U))
#define IDM_WOE_BP_RING_BASE(b)		(0x44cU + ((b) * 4U))
#define IDM_WOE_BP_RING_RD(b)		(0x470U + ((b) * 4U))
#define IDM_WOE_BP_RING_WR(b)		(0x464U + ((b) * 4U))
#define IDM_WOE_SPECIAL_GLB_CFG		0x5c0U

/* Relative to eth->nppt + NPPT_WOE2_BASE */
#define WOE2_CTRL			0x0000U
#define WOE2_TX_TRIGGERQ_WR_ADDR(r)	(0x0040U + ((r) * 4U))
#define WOE2_TX_RD_BY_WOE_CFG		0x0070U
#define WOE2_TX_CFG			0x0074U
#define WOE2_NP_SECTIONS_LEN		0x00c0U
#define WOE2_TXD_LEN			0x00c4U
#define WOE2_DMAD_LEN			0x00c8U
#define WOE2_TX_CPUDMAD_PRI		0x00ccU
#define WOE2_TX_STOP_IN_THD_MIN		0x00d0U
#define WOE2_TX_AGAIN_IN_THD_MIN	0x00d4U
#define WOE2_DEFAULT_TXD(i)		(0x0100U + ((i) * 4U))
#define WOE2_DEFAULT_DMAD(i)		(0x0180U + ((i) * 4U))
#define WOE2_NP_SECTION_MAP(k)		(0x01c0U + ((k) * 4U))
#define WOE2_TXD_FIELD_LOC(i)		(0x02c0U + ((i) * 4U))
#define WOE2_DMAD_FIELD_LOC(i)		(0x0300U + ((i) * 4U))

#define WOE2_TOKEN_RING_BASE(b)		(0x0380U + ((b) * 0x18U))
#define WOE2_TOKEN_RING_WR(b)		(0x0384U + ((b) * 0x18U))
#define WOE2_TOKEN_RING_RD(b)		(0x0388U + ((b) * 0x18U))
#define WOE2_TOKEN_RING_DEPTH(b)	(0x038cU + ((b) * 0x18U))
#define WOE2_FREE_AXI_BARRIER		0x03b8U

#define WOE2_TXD_RING_BASE(r)		(0x03c8U + ((r) * 0x18U))
#define WOE2_TXD_RING_WR(r)		(0x03ccU + ((r) * 0x18U))
#define WOE2_TXD_RING_RD(r)		(0x03d0U + ((r) * 0x18U))
#define WOE2_TXD_RING_DEPTH(r)		(0x03d4U + ((r) * 0x18U))

#define WOE2_CPU_DMAD_RD_ACK(b)		(0x0458U + ((b) * 0x1cU))
#define WOE2_CPU_DMAD_BASE(b)		(0x045cU + ((b) * 0x1cU))
#define WOE2_CPU_DMAD_WR(b)		(0x0460U + ((b) * 0x1cU))
#define WOE2_CPU_DMAD_RD(b)		(0x0464U + ((b) * 0x1cU))
#define WOE2_CPU_DMAD_DEPTH(b)		(0x0468U + ((b) * 0x1cU))

#define WOE2_WIFI_DMAD_BASE(r)		(0x04acU + ((r) * 0x1cU))
#define WOE2_WIFI_DMAD_WR(r)		(0x04b0U + ((r) * 0x1cU))
#define WOE2_WIFI_DMAD_RD(r)		(0x04b4U + ((r) * 0x1cU))
#define WOE2_WIFI_DMAD_DEPTH(r)		(0x04b8U + ((r) * 0x1cU))
#define WOE2_WIFI_DMAD_CPU_WR(r)	(0x04bcU + ((r) * 0x1cU))

#define WOE2_CPU_DMAD_INT_THD(b)	(0x05c0U + ((b) * 4U))
#define WOE2_CPU_DMAD_INT_TIMEOUT(b)	(0x0600U + ((b) * 4U))
#define WOE2_TX_TRIGGER_PKTCNT_THD(r)	(0x0644U + ((r) * 4U))
#define WOE2_TX_TRIGGER_TIMEOUT_THD(r)	(0x0680U + ((r) * 4U))
#define WOE2_TX_INT_EN			0x0740U
#define WOE2_TX_INT_STATUS		0x0748U
#define WOE2_SER_MODE_EN		0x074cU
#define WOE2_TXQM_RING_EN		0x0754U
#define WOE2_EXT_QUE_NUM0		0x08dcU
#define WOE2_EXT_QUE_NUM1		0x08e0U
#define WOE2_EXT_QUE_THD_REF		0x08e4U
#define WOE2_OTHER_A0C			0x0a0cU
#define WOE2_CPU_MAP_TX_RING		0x0a14U
#define WOE2_TXQM_WPTR_EN		0x0a18U
#define WOE2_EXT_QUE_HI_TH(r)		(0x0a1cU + ((r) * 4U))
#define WOE2_EXT_QUE_LO_TH(r)		(0x0a34U + ((r) * 4U))
#define WOE2_TKPLA_BASE			0x0c00U
#define WOE2_TKPLA_WR			0x0c04U
#define WOE2_TKPLA_RD			0x0c08U
#define WOE2_TKPLA_DEPTH		0x0c0cU
#define WOE2_TKPLA_INT_THRD		0x0c10U
#define WOE2_TKPLA_TIMEOUT_THRD		0x0c14U
#define WOE2_TKPLA_WRP_UPDATE		0x0c18U
#define WOE2_TXBM_RING_BAND_MAP		0x0c20U
#define WOE2_TOKEN_LO_TH(b)		(0x0c40U + ((b) * 4U))
#define WOE2_TRIGGER_TIMEOUT_EN		0x0d80U
#define WOE2_RING_STEP_CFG		0x0d8cU
#define WOE2_RX_RING_EN			0x1000U

#define WOE2_TXQM_BAND_MASK(b, r)	(BIT(r) | BIT(6U + (r)) | BIT(12U + (b)))

#define WOE2_BP0_DEPTH			4096U
#define WOE2_BP1_DEPTH			8192U
#define WOE2_TXD_DEPTH			2048U
#define WOE2_TKPLA_RING_DEPTH		4096U

/* Odd sentinel stored in token_pa_map[rel] when MT76 TX_FREE_DONE arrives
 * before WOE2 writes the corresponding (token, buf_pa) entry to TKPLA.
 * Valid payload_pa addresses are 2048-byte aligned (>= 0x80000000).
 */
#define WOE2_TOK_EARLY_FREE		1U
#define WOE2_TOK_NO_BUF			2U

#define WOE_CTRL_ENABLE_TX		(BIT(0) | BIT(2))
#define WOE_TXD_ENTRY_SIZE		76U
#define WOE_PAYLOAD_BUF_SIZE		2048U
#define WOE_RED_QID_BASE		377U	/* ZX279132: 0x179, 0x17a */

struct zx_woe_dmad {
	__le32 buf0;
	__le32 ctrl;
	__le32 buf1;
	__le32 info;
} __packed;

struct zx_woe2_tkpla_entry {
	__le16 token;
	u8 buf_cnt;
	u8 rsvd0;
	__le32 buf_pa;
} __packed;
static_assert(sizeof(struct zx_woe2_tkpla_entry) == 8);

struct zx_woe_engine {
	struct zx279132_woe *woe;
	void __iomem *regs;
	u8 band;
	u8 hw_ring;
	u32 np_port;
	u32 red_qid;
	u32 rst_bit;
	int tx_irq;

	u32 depth;		/* token ring depth */
	u32 bp_depth;		/* payload buffer & BP ring depth */
	u32 txd_depth;		/* WOE TXD ring depth */
	u32 token_start;
	u32 trigger_pa;

	struct zx_woe_dmad *wifi_dmad_va;
	dma_addr_t wifi_dmad_pa;

	struct zx_woe_dmad *ext_dmad_va;
	dma_addr_t ext_dmad_pa;

	struct zx_woe_dmad *cpu_dmad_va;
	dma_addr_t cpu_dmad_pa;

	void *woe_txd_va;
	dma_addr_t woe_txd_pa;

	union {
		__le32 *buf_ring_va;
		__be32 *buf_ring_va_be;
	};
	dma_addr_t buf_ring_pa;

	union {
		__le16 *token_ring_va;
		__be16 *token_ring_va_be;
	};
	dma_addr_t token_ring_pa;

	void *payload_va;
	dma_addr_t payload_pa;

	u32 *token_pa_map;

	spinlock_t cpu_lock;	/* protects cpu_dmad pointers & TX recovery IRQ */
	u32 cpu_sw_wr;

	spinlock_t free_lock;	/* protects buf_ring, token_ring, wifi_dmad_rd */
	u32 buf_sw_wr;
	u32 buf_map_rd;
	u32 token_sw_wr;
	u32 woe_txd_rd;
	u32 wifi_dmad_rd;

	bool attached;
	bool started;

	u64 cpu_kick_cnt;
	u64 irq_cnt;
	u64 hw_offload_tx_done;
	u64 cpu_slow_tx_done;
	u64 tokens_freed;
	u64 tkpla_miss_cnt;
};

struct zx279132_woe {
	struct zx279132_eth *eth;
	struct device *dev;
	bool is_v2;
	bool ser_global_done;
	spinlock_t rst_lock;

	void __iomem *v2_regs;
	struct zx_woe2_tkpla_entry *tkpla_va;
	dma_addr_t tkpla_pa;
	spinlock_t tkpla_lock;
	u32 tkpla_rd;
	struct tasklet_struct tkpla_tasklet;
	u64 tkpla_paired_cnt;
	u64 tkpla_invalid_cnt;

	void *mem_va;
	phys_addr_t mem_pa;
	size_t mem_size;
	u32 pcie_bar0;

	struct zx_woe_engine eng[ZX279132_WOE_NUM_ENGINES];
	struct dentry *dbg_woe;
};

static struct zx279132_woe *zx_woe_singleton;

static void zx_woe_pulse_reset_bit(struct zx279132_woe *woe, u32 rst_bit)
{
	void __iomem *rst_reg = woe->eth->nppt + NPPT_RST_CTRL;
	unsigned long flags;
	u32 v;

	/* NPPT_RST_CTRL WOE reset bits are ACTIVE-LOW (0=reset, 1=run) */
	spin_lock_irqsave(&woe->rst_lock, flags);
	v = readl(rst_reg);
	writel(v & ~rst_bit, rst_reg);
	spin_unlock_irqrestore(&woe->rst_lock, flags);

	udelay(50);

	spin_lock_irqsave(&woe->rst_lock, flags);
	v = readl(rst_reg);
	writel(v | rst_bit, rst_reg);
	spin_unlock_irqrestore(&woe->rst_lock, flags);

	udelay(50);
}

/* ---------- ZX279132 WOE v1 Hardware Setup & IRQ ---------- */

static void zx_woe1_hw_setup_engine(struct zx_woe_engine *eng)
{
	static const u32 np_map_mt7916[10] = {
		[0] = 0x00000000U,
		[1] = 0x00000000U,
		[2] = 0x82000000U, /* DW0[31:16] */
		[3] = 0x80000000U, /* DW0[15:0] */
		[4] = 0x86000000U, /* DW1[31:16] */
		[5] = 0x84000000U, /* DW1[15:0] */
		[6] = 0xc0000000U, /* DW16[15:0] = fw_txp.len[0] */
		[7] = 0xa0000000U, /* DW8[15:0]  = fw_txp.flags */
		[8] = 0xa6000000U, /* DW9[31:16] = nbuf | rept_wds_wcid[15:8] */
		[9] = 0xa4000000U, /* DW9[15:0]  = rept_wds_wcid[7:0] | bss_idx */
	};
	void __iomem *regs = eng->regs;
	u32 i;

	zx_woe_pulse_reset_bit(eng->woe, eng->rst_bit);

	writel(0U, regs + WOE_CTRL);
	writel(1U, regs + WOE_RESET_TX_PTRS);
	udelay(10);
	writel(0U, regs + WOE_RESET_TX_PTRS);

	/* Descriptor synthesis & timing parameters (MT7916 mode) */
	writel(0x0000ffffU, regs + WOE_TX_INVALID_SIGN);
	writel(0x0000005cU, regs + WOE_NP_SECTIONS_LEN);
	writel(WOE_TXD_ENTRY_SIZE, regs + WOE_TXD_LEN);
	writel(BIT(6) | 16U, regs + WOE_DMAD_CFG);
	writel(1U, regs + WOE_TX_CPU_DMAD_PRI);
	writel(100000U, regs + WOE_TX_EXTDMAD_RD_TIMEOUT);
	writel(WOE_PAYLOAD_BUF_SIZE, regs + WOE_TX_PAYLOAD_SIZE);

	for (i = 0; i < 32U; i++) {
		u32 val = 0U;

		if (i == 1U)
			val = 0x80000000U; /* MT_TXD1_LONG_FORMAT */
		else if (i == 8U)
			val = 0x00010080U; /* token=1, flags=MT_CT_INFO_FROM_HOST */
		else if (i == 9U)
			val = 0x01000001U; /* nbuf = 1 */
		else if (i == 16U)
			val = 0x00000001U; /* non-zero default len[0] */
		writel(val, regs + WOE_DEFAULT_TXD(i));
	}

	writel(0x00000000U, regs + WOE_DEFAULT_DMAD(0));
	writel(0x004c4048U, regs + WOE_DEFAULT_DMAD(1)); /* SD_LEN0=76, LAST_SEC1, SD_LEN1=72 */
	writel(0x00000000U, regs + WOE_DEFAULT_DMAD(2));
	writel(0x00000000U, regs + WOE_DEFAULT_DMAD(3));

	for (i = 0; i < 40U; i++) {
		u32 val = (i < ARRAY_SIZE(np_map_mt7916)) ? np_map_mt7916[i] : 0U;

		writel(val, regs + WOE_NP_SECTION_MAP(i));
	}

	writel(0x0006ffffU, regs + WOE_PAYLOAD_LEN_LOC);
	writel(0x0000a801U, regs + WOE_PAYLOAD_ADDR_LOC);
	writel(0x00004401U, regs + WOE_TOKEN_LOC);
	writel(0x00000801U, regs + WOE_SDP0_LOC);
	writel(0x00002801U, regs + WOE_SDP1_LOC);

	/* Clear descriptor rings before arming pointers */
	memset(eng->wifi_dmad_va, 0,
	       ZX279132_WOE_WIFI_DMAD_DEPTH * sizeof(struct zx_woe_dmad));
	memset(eng->ext_dmad_va, 0, eng->depth * sizeof(struct zx_woe_dmad));
	memset(eng->cpu_dmad_va, 0,
	       ZX279132_WOE_CPU_DMAD_DEPTH * sizeof(struct zx_woe_dmad));
	memset(eng->woe_txd_va, 0, eng->depth * WOE_TXD_ENTRY_SIZE);

	/* Populate lockstep payload buffer pool & token ring */
	for (i = 0; i < eng->depth; i++) {
		u32 pa = (u32)(eng->payload_pa + (dma_addr_t)i * WOE_PAYLOAD_BUF_SIZE);

		eng->buf_ring_va[i] = cpu_to_le32(pa);
		eng->token_ring_va[i] = cpu_to_le16((u16)(eng->token_start + i));
		eng->token_pa_map[i] = pa;
	}

	eng->buf_sw_wr = eng->depth - 1U;
	eng->buf_map_rd = 0U;
	eng->token_sw_wr = eng->depth - 1U;
	eng->woe_txd_rd = 0U;
	eng->wifi_dmad_rd = 0U;
	eng->cpu_sw_wr = 0U;

	dma_wmb();

	writel((u32)eng->buf_ring_pa, regs + WOE_TX_BUF_RING_BASE);
	writel(eng->depth, regs + WOE_TX_BUF_RING_DEPTH);
	writel(eng->buf_sw_wr, regs + WOE_TX_BUF_RING_WR);

	writel((u32)eng->token_ring_pa, regs + WOE_TX_TOKEN_RING_BASE);
	writel(eng->depth, regs + WOE_TX_TOKEN_RING_DEPTH);
	writel(eng->token_sw_wr, regs + WOE_TX_TOKEN_RING_WR);

	writel((u32)eng->woe_txd_pa, regs + WOE_TX_TXD_RING_BASE);
	writel(0U, regs + WOE_TX_TXD_RING_RD);
	writel(eng->depth, regs + WOE_TX_TXD_RING_DEPTH);

	writel((u32)eng->cpu_dmad_pa, regs + WOE_TX_CPU_DMAD_BASE);
	writel(0U, regs + WOE_TX_CPU_DMAD_WR);
	writel(ZX279132_WOE_CPU_DMAD_DEPTH, regs + WOE_TX_CPU_DMAD_DEPTH);
	writel(0U, regs + WOE_TX_CPU_DMAD_RD_ACK);

	writel((u32)eng->wifi_dmad_pa, regs + WOE_TX_WIFI_DMAD_BASE);
	writel(0U, regs + WOE_TX_WIFI_DMAD_RD);
	writel(ZX279132_WOE_WIFI_DMAD_DEPTH, regs + WOE_TX_WIFI_DMAD_DEPTH);
	writel(0U, regs + WOE_TX_WIFI_DMAD_CPU_WR);

	writel((u32)eng->ext_dmad_pa, regs + WOE_TX_EXT_DMAD_BASE);
	writel(eng->depth, regs + WOE_TX_EXT_DMAD_DEPTH);

	/* Hardware PCIe WFDMA CPU_IDX trigger & recovery IRQ */
	writel(eng->trigger_pa, regs + WOE_TX_TRIGGERQ_WR_ADDR);
	writel(64U, regs + WOE_TX_TRIGGER_THD);
	writel(50U, regs + WOE_TX_TRIGGER_TIMEOUT_THD);
	writel(0U, regs + WOE_RING_PTR_MODE);
	writel(0U, regs + WOE_TX_INT_STATUS);
	writel(BIT(1), regs + WOE_TX_MODE_INT_CFG);
}

static irqreturn_t zx_woe1_tx_irq(int irq, void *dev_id)
{
	struct zx_woe_engine *eng = dev_id;
	void __iomem *regs = eng->regs;
	unsigned long flags;
	u32 st;

	spin_lock_irqsave(&eng->cpu_lock, flags);
	st = readl(regs + WOE_TX_INT_STATUS);
	if (!st) {
		spin_unlock_irqrestore(&eng->cpu_lock, flags);
		return IRQ_NONE;
	}

	if (st & BIT(1)) {
		u32 hw_rd = readl(regs + WOE_TX_CPU_DMAD_RD);
		u32 hw_wr;

		writel(hw_rd, regs + WOE_TX_CPU_DMAD_RD_ACK);
		hw_wr = readl(regs + WOE_TX_CPU_DMAD_WR);
		if (hw_wr == hw_rd && eng->cpu_sw_wr != hw_wr)
			writel(eng->cpu_sw_wr, regs + WOE_TX_CPU_DMAD_WR);
	}

	writel(0U, regs + WOE_TX_INT_STATUS);
	eng->irq_cnt++;
	spin_unlock_irqrestore(&eng->cpu_lock, flags);

	return IRQ_HANDLED;
}

/* ---------- ZX279133 WOE v2 Unified Setup, TKPLA & IRQ ---------- */

static void zx_woe_commit_free_ptrs(struct zx_woe_engine *eng);

static void zx_woe2_recycle_token_locked(struct zx_woe_engine *eng,
					 u16 token, u32 freed_pa)
{
	eng->buf_sw_wr++;
	if (eng->buf_sw_wr >= eng->bp_depth)
		eng->buf_sw_wr = 0U;
	eng->buf_ring_va_be[eng->buf_sw_wr] = cpu_to_be32(freed_pa);

	eng->token_sw_wr++;
	if (eng->token_sw_wr >= eng->depth)
		eng->token_sw_wr = 0U;
	eng->token_ring_va_be[eng->token_sw_wr] = cpu_to_be16(token);

	eng->tokens_freed++;
}

static void zx_woe2_recycle_token_only_locked(struct zx_woe_engine *eng,
					      u16 token)
{
	eng->token_sw_wr++;
	if (eng->token_sw_wr >= eng->depth)
		eng->token_sw_wr = 0U;
	eng->token_ring_va_be[eng->token_sw_wr] = cpu_to_be16(token);

	eng->tokens_freed++;
}

static void zx_woe2_drain_tkpla(struct zx279132_woe *woe)
{
	void __iomem *regs = woe->v2_regs;
	bool need_commit[ZX279132_WOE_NUM_ENGINES] = { false, false };
	unsigned long flags;
	u32 hw_wr, guard = 0;
	int b;

	spin_lock_irqsave(&woe->tkpla_lock, flags);
	hw_wr = readl(regs + WOE2_TKPLA_WR);
	if (unlikely(hw_wr >= WOE2_TKPLA_RING_DEPTH)) {
		spin_unlock_irqrestore(&woe->tkpla_lock, flags);
		return;
	}
	if (woe->tkpla_rd == hw_wr) {
		spin_unlock_irqrestore(&woe->tkpla_lock, flags);
		return;
	}

	dma_rmb();
	while (woe->tkpla_rd != hw_wr && guard < WOE2_TKPLA_RING_DEPTH) {
		struct zx_woe2_tkpla_entry *e = &woe->tkpla_va[woe->tkpla_rd];
		u8 cnt = READ_ONCE(e->buf_cnt) & 0x1fU;
		u32 pa = le32_to_cpu(READ_ONCE(e->buf_pa));
		struct zx_woe_engine *eng = NULL;
		u16 tok;
		int retry;

		/* Brief non-blocking retry for AXI write landing; NEVER break/stall tkpla_rd */
		for (retry = 0; unlikely((!cnt || !pa) && retry < 4); retry++) {
			cpu_relax();
			dma_rmb();
			cnt = READ_ONCE(e->buf_cnt) & 0x1fU;
			pa = le32_to_cpu(READ_ONCE(e->buf_pa));
		}

		dma_rmb();
		tok = le16_to_cpu(READ_ONCE(e->token));
		if (tok >= woe->eng[0].token_start &&
		    tok < woe->eng[0].token_start + woe->eng[0].depth)
			eng = &woe->eng[0];
		else if (tok >= woe->eng[1].token_start &&
			 tok < woe->eng[1].token_start + woe->eng[1].depth)
			eng = &woe->eng[1];

		if (likely(cnt >= 1U && cnt <= 13U && pa && !(pa & 0xfU) && eng)) {
			u32 pool_start = (u32)eng->payload_pa;
			u32 pool_end = pool_start +
				       eng->bp_depth * WOE_PAYLOAD_BUF_SIZE;

			if (likely(pa >= pool_start && pa < pool_end)) {
				u32 rel = tok - eng->token_start;

				spin_lock(&eng->free_lock);
				if (unlikely(eng->token_pa_map[rel] ==
					     WOE2_TOK_EARLY_FREE)) {
					eng->token_pa_map[rel] = 0U;
					zx_woe2_recycle_token_locked(eng, tok, pa);
					need_commit[eng->band] = true;
				} else {
					eng->token_pa_map[rel] = pa;
				}
				spin_unlock(&eng->free_lock);
				woe->tkpla_paired_cnt++;
			} else {
				u32 rel = tok - eng->token_start;

				woe->tkpla_invalid_cnt++;
				spin_lock(&eng->free_lock);
				if (eng->token_pa_map[rel] == WOE2_TOK_EARLY_FREE) {
					eng->token_pa_map[rel] = 0U;
					zx_woe2_recycle_token_only_locked(eng, tok);
					need_commit[eng->band] = true;
				} else if (!eng->token_pa_map[rel]) {
					eng->token_pa_map[rel] = WOE2_TOK_NO_BUF;
				}
				spin_unlock(&eng->free_lock);
			}
		} else {
			woe->tkpla_invalid_cnt++;
			if (eng) {
				u32 rel = tok - eng->token_start;

				spin_lock(&eng->free_lock);
				if (eng->token_pa_map[rel] == WOE2_TOK_EARLY_FREE) {
					eng->token_pa_map[rel] = 0U;
					zx_woe2_recycle_token_only_locked(eng, tok);
					need_commit[eng->band] = true;
				} else if (!eng->token_pa_map[rel]) {
					eng->token_pa_map[rel] = WOE2_TOK_NO_BUF;
				}
				spin_unlock(&eng->free_lock);
			}
		}

		/* Clear sentinel so wrapped slots never expose stale entries */
		WRITE_ONCE(e->buf_cnt, 0U);
		WRITE_ONCE(e->buf_pa, 0U);

		woe->tkpla_rd++;
		if (woe->tkpla_rd >= WOE2_TKPLA_RING_DEPTH)
			woe->tkpla_rd = 0U;
		guard++;
	}

	if (guard > 0) {
		dma_wmb();
		writel(woe->tkpla_rd, regs + WOE2_TKPLA_WRP_UPDATE);
		writel(woe->tkpla_rd, regs + WOE2_TKPLA_RD);
		for (b = 0; b < ZX279132_WOE_NUM_ENGINES; b++) {
			if (!need_commit[b])
				continue;
			spin_lock(&woe->eng[b].free_lock);
			zx_woe_commit_free_ptrs(&woe->eng[b]);
			spin_unlock(&woe->eng[b].free_lock);
		}
	}
	spin_unlock_irqrestore(&woe->tkpla_lock, flags);
}

static void zx_woe2_tkpla_tasklet(struct tasklet_struct *t)
{
	struct zx279132_woe *woe = from_tasklet(woe, t, tkpla_tasklet);
	unsigned long rflags;

	zx_woe2_drain_tkpla(woe);

	spin_lock_irqsave(&woe->rst_lock, rflags);
	if (woe->eng[0].started || woe->eng[1].started)
		writel(readl(woe->v2_regs + WOE2_TX_INT_EN) | BIT(12),
		       woe->v2_regs + WOE2_TX_INT_EN);
	spin_unlock_irqrestore(&woe->rst_lock, rflags);
}

static void zx_woe2_hw_global_init(struct zx279132_woe *woe)
{
	static const u32 np_map_v2_mt7915[5] = {
		[0] = 0x00000000U,
		[1] = 0x80000000U, /* KEY[0x64..0x65] -> TXD DW0[15:0] */
		[2] = 0xc0000000U, /* KEY[0x68..0x69] -> TXD DW16[15:0] */
		[3] = 0xa6000000U, /* KEY[0x6c..0x6d] -> TXD DW9[31:16] */
		[4] = 0xa4000000U, /* KEY[0x6e..0x6f] -> TXD DW9[15:0] */
	};
	struct zx279132_eth *eth = woe->eth;
	void __iomem *nppt = eth->nppt;
	void __iomem *regs = woe->v2_regs;
	unsigned long flags;
	u32 i, v23, hi_th, lo_th;

	/* Enable WOE clock gates & soft-reset unified WOE v2 block once */
	writel(readl(nppt + NPPT_CLK_GATE_CTRL) | BIT(22) | BIT(23),
	       nppt + NPPT_CLK_GATE_CTRL);
	zx_woe_pulse_reset_bit(woe, NPPT_RST_WOE0);

	writel(0U, regs + WOE2_CTRL);
	writel(0U, regs + WOE2_RX_RING_EN);
	writel(0U, regs + WOE2_TX_RD_BY_WOE_CFG);
	writel(0U, regs + WOE2_TXQM_RING_EN);
	writel(0U, regs + WOE2_SER_MODE_EN);
	writel(0U, regs + WOE2_TXQM_WPTR_EN);
	writel(0U, regs + WOE2_TXBM_RING_BAND_MAP);
	writel(0x7U, nppt + NPPT_IDM_BASE + IDM_WOE_SPECIAL_GLB_CFG);

	/* NPPT global EXT mode, 16B descriptor, band map, WSCH & QID mapping */
	writel(1U, nppt + NPPT_WOE_GLB_EXT_MODE);
	writel(0U, nppt + NPPT_WOE_GLB_DESC_MODE); /* 0 = EXT 16B descriptor */
	writel(0x00000100U, nppt + NPPT_WOE_GLB_RING_BAND_MAP); /* ring 0->b0, ring 2->b1 */
	writel(0U, nppt + NPPT_WOE_GLB_BAND_DROP_EN);

	writel(readl(nppt + NPPT_TM_WSCH_CTRL) & ~0x3f02U,
	       nppt + NPPT_TM_WSCH_CTRL);
	writel(readl(nppt + NPPT_TM_WSCH_SPEND_BYTE) & ~0xff00U,
	       nppt + NPPT_TM_WSCH_SPEND_BYTE);

	writel((0x187U << 0) | (0x188U << 9) | (0x189U << 18),
	       regs + WOE2_EXT_QUE_NUM0);
	writel((0x18aU << 0) | (0x18bU << 9) | (0x18cU << 18),
	       regs + WOE2_EXT_QUE_NUM1);
	writel((0U << 0) | (2U << 3), regs + WOE2_CPU_MAP_TX_RING);

	/* woeTxSetupMT7915 descriptor synthesis */
	writel(0x0000000bU, regs + WOE2_TX_CFG);
	writel(16U, regs + WOE2_NP_SECTIONS_LEN);
	writel(WOE_TXD_ENTRY_SIZE, regs + WOE2_TXD_LEN);
	writel(16U, regs + WOE2_DMAD_LEN);
	writel(1U, regs + WOE2_TX_CPUDMAD_PRI);
	writel(100U, regs + WOE2_TX_STOP_IN_THD_MIN);
	writel(200U, regs + WOE2_TX_AGAIN_IN_THD_MIN);

	for (i = 0; i < 32U; i++) {
		u32 val = 0U;

		if (i == 1U)
			val = 0x80000000U; /* MT_TXD1_LONG_FORMAT */
		else if (i == 8U)
			val = 0x00010080U; /* token=1, flags=MT_CT_INFO_FROM_HOST */
		else if (i == 9U)
			val = 0x01000001U; /* nbuf = 1 */
		else if (i == 16U)
			val = 0x00000001U;
		writel(val, regs + WOE2_DEFAULT_TXD(i));
	}

	writel(0x00000000U, regs + WOE2_DEFAULT_DMAD(0));
	writel(0x004c4048U, regs + WOE2_DEFAULT_DMAD(1));
	for (i = 2U; i < 8U; i++)
		writel(0U, regs + WOE2_DEFAULT_DMAD(i));

	for (i = 0; i < 40U; i++) {
		u32 val = (i < ARRAY_SIZE(np_map_v2_mt7915)) ?
			  np_map_v2_mt7915[i] : 0U;

		writel(val, regs + WOE2_NP_SECTION_MAP(i));
	}

	writel(0x0000a801U, regs + WOE2_TXD_FIELD_LOC(0)); /* payload_pa -> TXD DW10 */
	writel(0x00004401U, regs + WOE2_TXD_FIELD_LOC(1)); /* token -> TXD DW8[31:16] */
	writel(0U, regs + WOE2_TXD_FIELD_LOC(2));
	writel(0U, regs + WOE2_TXD_FIELD_LOC(3));
	writel(0x00000801U, regs + WOE2_DMAD_FIELD_LOC(0)); /* SDP0 = txd_pa */
	writel(0x00002801U, regs + WOE2_DMAD_FIELD_LOC(1)); /* SDP1 = payload_pa */
	writel(readl(regs + WOE2_RING_STEP_CFG) & 0x00003fffU,
	       regs + WOE2_RING_STEP_CFG);

	/* Global TKPLA token-to-buffer reporting ring */
	memset(woe->tkpla_va, 0,
	       WOE2_TKPLA_RING_DEPTH * sizeof(struct zx_woe2_tkpla_entry));
	dma_wmb();

	spin_lock_irqsave(&woe->tkpla_lock, flags);
	woe->tkpla_rd = 0U;
	writel((u32)woe->tkpla_pa, regs + WOE2_TKPLA_BASE);
	writel(0U, regs + WOE2_TKPLA_RD);
	writel(WOE2_TKPLA_RING_DEPTH, regs + WOE2_TKPLA_DEPTH);
	writel(64U, regs + WOE2_TKPLA_INT_THRD);
	writel(10000U, regs + WOE2_TKPLA_TIMEOUT_THRD);
	spin_unlock_irqrestore(&woe->tkpla_lock, flags);

	/* woeOtherSetting EXT queue & token low-water thresholds */
	v23 = readl(regs + WOE2_EXT_QUE_THD_REF) & 0xfU;
	hi_th = 0x145U - v23;
	lo_th = 0xe1U - v23;
	for (i = 0; i < 6U; i++) {
		writel(hi_th, regs + WOE2_EXT_QUE_HI_TH(i));
		writel(lo_th, regs + WOE2_EXT_QUE_LO_TH(i));
	}
	for (i = 0; i < 3U; i++)
		writel(lo_th, regs + WOE2_TOKEN_LO_TH(i));
	writel((readl(nppt + NPPT_TM_RED_SH_MAX1) & 0x0000ffffU) | 0x0f000000U,
	       nppt + NPPT_TM_RED_SH_MAX1);
	writel(readl(regs + WOE2_OTHER_A0C) & ~0x1dU, regs + WOE2_OTHER_A0C);

	/* WOE2_TX_INT_STATUS is Write-0-to-Clear (BIC); enable TKPLA IRQ only */
	writel(0U, regs + WOE2_TX_INT_STATUS);
	writel(BIT(12), regs + WOE2_TX_INT_EN);
}

static void zx_woe2_hw_setup_band(struct zx_woe_engine *eng)
{
	struct zx279132_woe *woe = eng->woe;
	void __iomem *regs = woe->v2_regs;
	void __iomem *idm = woe->eth->nppt + NPPT_IDM_BASE;
	u8 b = eng->band;
	u8 r = eng->hw_ring;
	unsigned long flags;
	u32 i;

	spin_lock_irqsave(&woe->rst_lock, flags);
	writel(readl(regs + WOE2_TXQM_RING_EN) & ~WOE2_TXQM_BAND_MASK(b, r),
	       regs + WOE2_TXQM_RING_EN);
	spin_unlock_irqrestore(&woe->rst_lock, flags);

	memset(eng->wifi_dmad_va, 0,
	       ZX279132_WOE_WIFI_DMAD_DEPTH * sizeof(struct zx_woe_dmad));
	memset(eng->cpu_dmad_va, 0,
	       ZX279132_WOE_CPU_DMAD_DEPTH * sizeof(struct zx_woe_dmad));
	memset(eng->woe_txd_va, 0, eng->txd_depth * WOE_TXD_ENTRY_SIZE);

	/* IDM BP ring uses BIG-ENDIAN __be32 PAs on ZX279133 */
	for (i = 0; i < eng->bp_depth; i++) {
		u32 pa = (u32)(eng->payload_pa +
			       (dma_addr_t)i * WOE_PAYLOAD_BUF_SIZE);

		eng->buf_ring_va_be[i] = cpu_to_be32(pa);
	}

	/* WOE v2 token ring uses BIG-ENDIAN __be16 tokens; TKPLA pairs PAs on TX */
	for (i = 0; i < eng->depth; i++) {
		eng->token_ring_va_be[i] = cpu_to_be16((u16)(eng->token_start + i));
		WRITE_ONCE(eng->token_pa_map[i], 0U);
	}

	eng->buf_sw_wr = eng->bp_depth - 1U;
	eng->buf_map_rd = 0U;
	eng->token_sw_wr = eng->depth - 1U;
	eng->woe_txd_rd = 0U;
	eng->wifi_dmad_rd = 0U;
	eng->cpu_sw_wr = 0U;

	dma_wmb();

	/* IDM WOE BP ring: bits[31:21] = depth (4096-unit - 1), preserve bits[20:0] (0x300) */
	writel((u32)eng->buf_ring_pa, idm + IDM_WOE_BP_RING_BASE(b));
	{
		u32 bp_cfg = readl(idm + IDM_WOE_BP_RING_DEPTH(b)) & 0x001fffffU;

		if (!bp_cfg)
			bp_cfg = 0x00000300U;
		bp_cfg |= (((eng->bp_depth >> 12) - 1U) & 0x7ffU) << 21;
		writel(bp_cfg, idm + IDM_WOE_BP_RING_DEPTH(b));
	}
	writel(eng->buf_sw_wr, idm + IDM_WOE_BP_RING_WR(b));

	/* Token ring (band-indexed) */
	writel((u32)eng->token_ring_pa, regs + WOE2_TOKEN_RING_BASE(b));
	writel(eng->depth, regs + WOE2_TOKEN_RING_DEPTH(b));
	writel(eng->token_sw_wr, regs + WOE2_TOKEN_RING_WR(b));

	/* WOE TXD ring (hw_ring-indexed) */
	writel((u32)eng->woe_txd_pa, regs + WOE2_TXD_RING_BASE(r));
	writel(0U, regs + WOE2_TXD_RING_RD(r));
	writel(eng->txd_depth, regs + WOE2_TXD_RING_DEPTH(r));

	/* CPU DMAD ring (band-indexed) */
	writel(0U, regs + WOE2_CPU_DMAD_RD_ACK(b));
	writel((u32)eng->cpu_dmad_pa, regs + WOE2_CPU_DMAD_BASE(b));
	writel(0U, regs + WOE2_CPU_DMAD_WR(b));
	writel(ZX279132_WOE_CPU_DMAD_DEPTH, regs + WOE2_CPU_DMAD_DEPTH(b));
	writel(15U, regs + WOE2_CPU_DMAD_INT_THD(b));
	writel(5U, regs + WOE2_CPU_DMAD_INT_TIMEOUT(b));

	/* Wi-Fi chip DMAD ring (hw_ring-indexed) */
	writel((u32)eng->wifi_dmad_pa, regs + WOE2_WIFI_DMAD_BASE(r));
	writel(0U, regs + WOE2_WIFI_DMAD_RD(r));
	writel(ZX279132_WOE_WIFI_DMAD_DEPTH, regs + WOE2_WIFI_DMAD_DEPTH(r));
	writel(0U, regs + WOE2_WIFI_DMAD_CPU_WR(r));

	/* PCIe WFDMA CPU_IDX doorbell trigger (hw_ring-indexed).
	 * WOE2 inter-packet idle timer runs at 2 MHz (0.5 us/tick);
	 * 600 = 300 us (> 125 us XG-PON GTC frame), while PKTCNT=16 keeps
	 * WFDMA/PLE pipelined without stalling slow-start or tail packets.
	 */
	writel(eng->trigger_pa, regs + WOE2_TX_TRIGGERQ_WR_ADDR(r));
	writel(64U, regs + WOE2_TX_TRIGGER_PKTCNT_THD(r));
	writel(50U, regs + WOE2_TX_TRIGGER_TIMEOUT_THD(r));

	spin_lock_irqsave(&woe->rst_lock, flags);
	writel((readl(regs + WOE2_TXBM_RING_BAND_MAP) & ~(0x3U << (r * 2U))) |
	       ((u32)b << (r * 2U)),
	       regs + WOE2_TXBM_RING_BAND_MAP);
	writel(readl(regs + WOE2_SER_MODE_EN) &
	       ~(BIT(r) | BIT(6U + b) | BIT(9U + b)),
	       regs + WOE2_SER_MODE_EN);
	writel(0U, regs + WOE2_TXQM_WPTR_EN);
	writel(readl(regs + WOE2_TXQM_RING_EN) | WOE2_TXQM_BAND_MASK(b, r),
	       regs + WOE2_TXQM_RING_EN);
	writel((readl(regs + WOE2_TRIGGER_TIMEOUT_EN) & ~(BIT(7U) | BIT(8U))) |
	       BIT(0) | BIT(1U + r),
	       regs + WOE2_TRIGGER_TIMEOUT_EN);
	spin_unlock_irqrestore(&woe->rst_lock, flags);
}

static irqreturn_t zx_woe2_tx_irq(int irq, void *dev_id)
{
	struct zx279132_woe *woe = dev_id;
	void __iomem *regs = woe->v2_regs;
	u32 st;
	unsigned long rflags;
	int b;

	st = readl(regs + WOE2_TX_INT_STATUS);
	if (!st)
		return IRQ_NONE;

	if (st & BIT(12)) {
		spin_lock_irqsave(&woe->rst_lock, rflags);
		writel(readl(regs + WOE2_TX_INT_EN) & ~BIT(12),
		       regs + WOE2_TX_INT_EN);
		spin_unlock_irqrestore(&woe->rst_lock, rflags);
		tasklet_schedule(&woe->tkpla_tasklet);
		woe->eng[0].irq_cnt++;
	}

	for (b = 0; b < ZX279132_WOE_NUM_ENGINES; b++) {
		struct zx_woe_engine *eng = &woe->eng[b];
		unsigned long flags;
		u32 hw_rd;

		if (!(st & BIT(6 + b)))
			continue;

		spin_lock_irqsave(&eng->cpu_lock, flags);
		hw_rd = readl(regs + WOE2_CPU_DMAD_RD(b));
		writel(hw_rd, regs + WOE2_CPU_DMAD_RD_ACK(b));
		eng->irq_cnt++;
		spin_unlock_irqrestore(&eng->cpu_lock, flags);
	}

	/* WOE2_TX_INT_STATUS is Write-0-to-Clear (BIC) */
	spin_lock_irqsave(&woe->rst_lock, rflags);
	writel(readl(regs + WOE2_TX_INT_STATUS) & ~st,
	       regs + WOE2_TX_INT_STATUS);
	spin_unlock_irqrestore(&woe->rst_lock, rflags);

	return IRQ_HANDLED;
}

/* ---------- Public WOE API ---------- */

bool zx279132_woe_available(void)
{
	return READ_ONCE(zx_woe_singleton) != NULL;
}
EXPORT_SYMBOL_GPL(zx279132_woe_available);

int zx279132_woe_attach_band(u8 band_idx, u32 wfdma_cpu_idx_offset,
			     struct zx279132_woe_ring_info *out)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	unsigned long flags, fflags;

	if (!woe)
		return -ENODEV;
	if (band_idx >= ZX279132_WOE_NUM_ENGINES || !out)
		return -EINVAL;

	eng = &woe->eng[band_idx];

	spin_lock_irqsave(&eng->cpu_lock, flags);
	spin_lock_irqsave(&eng->free_lock, fflags);

	eng->started = false;
	eng->trigger_pa = (wfdma_cpu_idx_offset >= 0x10000000U) ?
			  wfdma_cpu_idx_offset :
			  (woe->pcie_bar0 + wfdma_cpu_idx_offset);
	if (woe->is_v2)
		zx_woe2_hw_setup_band(eng);
	else
		zx_woe1_hw_setup_engine(eng);
	eng->attached = true;

	out->cpu_dmad_va = eng->cpu_dmad_va;
	out->cpu_dmad_pa = eng->cpu_dmad_pa;
	out->cpu_dmad_depth = ZX279132_WOE_CPU_DMAD_DEPTH;
	out->wifi_dmad_va = eng->wifi_dmad_va;
	out->wifi_dmad_pa = eng->wifi_dmad_pa;
	out->wifi_dmad_depth = ZX279132_WOE_WIFI_DMAD_DEPTH;
	out->token_start = eng->token_start;
	out->token_size = eng->depth;

	spin_unlock_irqrestore(&eng->free_lock, fflags);
	spin_unlock_irqrestore(&eng->cpu_lock, flags);

	dev_info(woe->dev,
		 "WOE%u%s attached: hw_ring=%u np_port=%u trigger=0x%08x tokens=%u..%u bp=%u wifi_dmad=0x%08x cpu_dmad=0x%08x\n",
		 band_idx, woe->is_v2 ? "(v2)" : "", eng->hw_ring, eng->np_port,
		 eng->trigger_pa, eng->token_start,
		 eng->token_start + eng->depth - 1U, eng->bp_depth,
		 (u32)eng->wifi_dmad_pa, (u32)eng->cpu_dmad_pa);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279132_woe_attach_band);

int zx279132_woe_start_band(u8 band_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	unsigned long flags, rflags;
	u32 ctrl;

	if (!woe)
		return -ENODEV;
	if (band_idx >= ZX279132_WOE_NUM_ENGINES)
		return -EINVAL;

	eng = &woe->eng[band_idx];

	spin_lock_irqsave(&eng->cpu_lock, flags);
	if (!eng->attached) {
		spin_unlock_irqrestore(&eng->cpu_lock, flags);
		return -ENODEV;
	}
	if (woe->is_v2) {
		spin_lock_irqsave(&woe->rst_lock, rflags);
		writel(readl(woe->v2_regs + WOE2_TXQM_RING_EN) |
		       WOE2_TXQM_BAND_MASK(eng->band, eng->hw_ring),
		       woe->v2_regs + WOE2_TXQM_RING_EN);
		/* tx_en | woe_en = 0x5; keep rx_en = 0 so mt76 NAPI RX stays active */
		writel(WOE_CTRL_ENABLE_TX, woe->v2_regs + WOE2_CTRL);
		writel(readl(woe->v2_regs + WOE2_TX_INT_EN) | BIT(12),
		       woe->v2_regs + WOE2_TX_INT_EN);
		eng->started = true;
		ctrl = readl(woe->v2_regs + WOE2_CTRL);
		spin_unlock_irqrestore(&woe->rst_lock, rflags);
	} else {
		writel(WOE_CTRL_ENABLE_TX, eng->regs + WOE_CTRL);
		eng->started = true;
		ctrl = readl(eng->regs + WOE_CTRL);
	}
	spin_unlock_irqrestore(&eng->cpu_lock, flags);

	dev_info(woe->dev, "WOE%u started (ctrl=0x%08x)\n", band_idx, ctrl);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279132_woe_start_band);

void zx279132_woe_stop_band(u8 band_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	unsigned long flags, rflags;

	if (!woe || band_idx >= ZX279132_WOE_NUM_ENGINES)
		return;

	eng = &woe->eng[band_idx];
	zx279132_np_offload_flush_port(woe->eth, eng->np_port);

	spin_lock_irqsave(&eng->cpu_lock, flags);
	eng->started = false;
	if (woe->is_v2) {
		spin_lock_irqsave(&woe->rst_lock, rflags);
		writel(readl(woe->v2_regs + WOE2_TXQM_RING_EN) &
		       ~WOE2_TXQM_BAND_MASK(eng->band, eng->hw_ring),
		       woe->v2_regs + WOE2_TXQM_RING_EN);
		if (!woe->eng[0].started && !woe->eng[1].started)
			writel(0U, woe->v2_regs + WOE2_CTRL);
		spin_unlock_irqrestore(&woe->rst_lock, rflags);
	} else {
		writel(0U, eng->regs + WOE_CTRL);
	}
	spin_unlock_irqrestore(&eng->cpu_lock, flags);
}
EXPORT_SYMBOL_GPL(zx279132_woe_stop_band);

void zx279132_woe_detach_band(u8 band_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	unsigned long flags;

	if (!woe || band_idx >= ZX279132_WOE_NUM_ENGINES)
		return;

	zx279132_woe_stop_band(band_idx);

	eng = &woe->eng[band_idx];
	spin_lock_irqsave(&eng->cpu_lock, flags);
	eng->attached = false;
	spin_unlock_irqrestore(&eng->cpu_lock, flags);

	dev_info(woe->dev, "WOE%u detached\n", band_idx);
}
EXPORT_SYMBOL_GPL(zx279132_woe_detach_band);

void zx279132_woe_kick_cpu_tx(u8 band_idx, u32 cpu_wr_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	void __iomem *rd_reg, *ack_reg, *wr_reg;
	unsigned long flags;
	u32 hw_rd, hw_wr;

	if (unlikely(!woe || band_idx >= ZX279132_WOE_NUM_ENGINES))
		return;

	eng = &woe->eng[band_idx];
	dma_wmb();

	if (woe->is_v2) {
		rd_reg = woe->v2_regs + WOE2_CPU_DMAD_RD(band_idx);
		ack_reg = woe->v2_regs + WOE2_CPU_DMAD_RD_ACK(band_idx);
		wr_reg = woe->v2_regs + WOE2_CPU_DMAD_WR(band_idx);
	} else {
		rd_reg = eng->regs + WOE_TX_CPU_DMAD_RD;
		ack_reg = eng->regs + WOE_TX_CPU_DMAD_RD_ACK;
		wr_reg = eng->regs + WOE_TX_CPU_DMAD_WR;
	}

	spin_lock_irqsave(&eng->cpu_lock, flags);
	eng->cpu_sw_wr = cpu_wr_idx % ZX279132_WOE_CPU_DMAD_DEPTH;
	hw_rd = readl(rd_reg);
	writel(hw_rd, ack_reg);
	if (woe->is_v2) {
		writel(eng->cpu_sw_wr, wr_reg);
	} else {
		hw_wr = readl(wr_reg);
		if (hw_wr == hw_rd && eng->cpu_sw_wr != hw_wr)
			writel(eng->cpu_sw_wr, wr_reg);
	}
	eng->cpu_kick_cnt++;
	spin_unlock_irqrestore(&eng->cpu_lock, flags);
}
EXPORT_SYMBOL_GPL(zx279132_woe_kick_cpu_tx);

u32 zx279132_woe_read_cpu_dma_idx(u8 band_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	void __iomem *rd_reg, *ack_reg, *wr_reg;
	unsigned long flags;
	u32 hw_rd, hw_wr;

	if (unlikely(!woe || band_idx >= ZX279132_WOE_NUM_ENGINES))
		return 0;

	eng = &woe->eng[band_idx];
	if (woe->is_v2) {
		rd_reg = woe->v2_regs + WOE2_CPU_DMAD_RD(band_idx);
		ack_reg = woe->v2_regs + WOE2_CPU_DMAD_RD_ACK(band_idx);
		wr_reg = woe->v2_regs + WOE2_CPU_DMAD_WR(band_idx);
	} else {
		rd_reg = eng->regs + WOE_TX_CPU_DMAD_RD;
		ack_reg = eng->regs + WOE_TX_CPU_DMAD_RD_ACK;
		wr_reg = eng->regs + WOE_TX_CPU_DMAD_WR;
	}

	spin_lock_irqsave(&eng->cpu_lock, flags);
	hw_rd = readl(rd_reg);
	writel(hw_rd, ack_reg);
	if (!woe->is_v2) {
		hw_wr = readl(wr_reg);
		if (hw_wr == hw_rd && eng->cpu_sw_wr != hw_wr)
			writel(eng->cpu_sw_wr, wr_reg);
	}
	spin_unlock_irqrestore(&eng->cpu_lock, flags);

	return hw_rd;
}
EXPORT_SYMBOL_GPL(zx279132_woe_read_cpu_dma_idx);

static void zx_woe_free_token_locked(struct zx_woe_engine *eng, u16 token)
{
	struct zx279132_woe *woe = eng->woe;
	u32 rel = token - eng->token_start;
	u32 freed_pa;

	if (unlikely(rel >= eng->depth))
		return;

	freed_pa = READ_ONCE(eng->token_pa_map[rel]);
	if (woe->is_v2) {
		if (unlikely(freed_pa == WOE2_TOK_NO_BUF)) {
			eng->token_pa_map[rel] = 0U;
			zx_woe2_recycle_token_only_locked(eng, token);
			return;
		}
		if (unlikely(!freed_pa || freed_pa == WOE2_TOK_EARLY_FREE)) {
			eng->token_pa_map[rel] = WOE2_TOK_EARLY_FREE;
			return;
		}
		eng->token_pa_map[rel] = 0U;
		zx_woe2_recycle_token_locked(eng, token, freed_pa);
		return;
	}

	if (unlikely(!freed_pa))
		return;

	eng->buf_sw_wr++;
	if (eng->buf_sw_wr >= eng->depth)
		eng->buf_sw_wr = 0U;
	eng->buf_ring_va[eng->buf_sw_wr] = cpu_to_le32(freed_pa);

	eng->token_sw_wr++;
	if (eng->token_sw_wr >= eng->depth)
		eng->token_sw_wr = 0U;
	eng->token_ring_va[eng->token_sw_wr] = cpu_to_le16(token);

	eng->token_pa_map[rel] = le32_to_cpu(eng->buf_ring_va[eng->buf_map_rd]);
	eng->buf_map_rd++;
	if (eng->buf_map_rd >= eng->depth)
		eng->buf_map_rd = 0U;

	eng->tokens_freed++;
}

static void zx_woe_commit_free_ptrs(struct zx_woe_engine *eng)
{
	struct zx279132_woe *woe = eng->woe;

	dma_wmb();
	if (woe->is_v2) {
		writel(eng->buf_sw_wr,
		       woe->eth->nppt + NPPT_IDM_BASE +
		       IDM_WOE_BP_RING_WR(eng->band));
		(void)readl(woe->v2_regs + WOE2_FREE_AXI_BARRIER);
		writel(eng->token_sw_wr,
		       woe->v2_regs + WOE2_TOKEN_RING_WR(eng->band));
	} else {
		writel(eng->buf_sw_wr, eng->regs + WOE_TX_BUF_RING_WR);
		writel(eng->token_sw_wr, eng->regs + WOE_TX_TOKEN_RING_WR);
	}
}

void zx279132_woe_tx_free_tokens(const u16 *tokens, int count)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng0, *eng1;
	bool touched0 = false, touched1 = false;
	unsigned long flags = 0;
	int i;

	if (unlikely(!woe || !tokens || count <= 0))
		return;

	if (woe->is_v2)
		zx_woe2_drain_tkpla(woe);

	eng0 = &woe->eng[0];
	eng1 = &woe->eng[1];

	for (i = 0; i < count; i++) {
		u16 tok = tokens[i];

		if (tok >= eng0->token_start &&
		    tok < eng0->token_start + eng0->depth) {
			if (!touched0) {
				spin_lock_irqsave(&eng0->free_lock, flags);
				touched0 = true;
			}
			zx_woe_free_token_locked(eng0, tok);
		} else if (tok >= eng1->token_start &&
			   tok < eng1->token_start + eng1->depth) {
			if (touched0) {
				zx_woe_commit_free_ptrs(eng0);
				spin_unlock_irqrestore(&eng0->free_lock, flags);
				touched0 = false;
			}
			if (!touched1) {
				spin_lock_irqsave(&eng1->free_lock, flags);
				touched1 = true;
			}
			zx_woe_free_token_locked(eng1, tok);
		} else {
			continue;
		}

		if (touched0 && (i + 1 == count ||
		    tokens[i + 1] < eng0->token_start ||
		    tokens[i + 1] >= eng0->token_start + eng0->depth)) {
			zx_woe_commit_free_ptrs(eng0);
			spin_unlock_irqrestore(&eng0->free_lock, flags);
			touched0 = false;
		} else if (touched1 && (i + 1 == count ||
			   tokens[i + 1] < eng1->token_start ||
			   tokens[i + 1] >= eng1->token_start + eng1->depth)) {
			zx_woe_commit_free_ptrs(eng1);
			spin_unlock_irqrestore(&eng1->free_lock, flags);
			touched1 = false;
		}
	}

	if (touched0) {
		zx_woe_commit_free_ptrs(eng0);
		spin_unlock_irqrestore(&eng0->free_lock, flags);
	}
	if (touched1) {
		zx_woe_commit_free_ptrs(eng1);
		spin_unlock_irqrestore(&eng1->free_lock, flags);
	}
}
EXPORT_SYMBOL_GPL(zx279132_woe_tx_free_tokens);

void zx279132_woe_sync_wifi_tx_done(u8 band_idx, u32 wifi_dma_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	unsigned long flags;
	u32 txd_start, txd_end;

	if (unlikely(!woe || band_idx >= ZX279132_WOE_NUM_ENGINES ||
		     wifi_dma_idx >= ZX279132_WOE_WIFI_DMAD_DEPTH))
		return;

	eng = &woe->eng[band_idx];
	txd_start = (u32)eng->woe_txd_pa;
	txd_end = txd_start + eng->txd_depth * WOE_TXD_ENTRY_SIZE;

	spin_lock_irqsave(&eng->free_lock, flags);
	if (!eng->attached || eng->wifi_dmad_rd == wifi_dma_idx) {
		spin_unlock_irqrestore(&eng->free_lock, flags);
		return;
	}

	dma_rmb();
	while (eng->wifi_dmad_rd != wifi_dma_idx) {
		u32 sdp0 = le32_to_cpu(eng->wifi_dmad_va[eng->wifi_dmad_rd].buf0);

		if (sdp0 >= txd_start && sdp0 < txd_end) {
			eng->woe_txd_rd++;
			if (eng->woe_txd_rd >= eng->txd_depth)
				eng->woe_txd_rd = 0U;
			eng->hw_offload_tx_done++;
		} else {
			eng->cpu_slow_tx_done++;
		}

		eng->wifi_dmad_rd++;
		if (eng->wifi_dmad_rd >= ZX279132_WOE_WIFI_DMAD_DEPTH)
			eng->wifi_dmad_rd = 0U;
	}

	if (woe->is_v2) {
		writel(eng->woe_txd_rd,
		       woe->v2_regs + WOE2_TXD_RING_RD(eng->hw_ring));
		writel(eng->wifi_dmad_rd,
		       woe->v2_regs + WOE2_WIFI_DMAD_RD(eng->hw_ring));
	} else {
		writel(eng->woe_txd_rd, eng->regs + WOE_TX_TXD_RING_RD);
		writel(eng->wifi_dmad_rd, eng->regs + WOE_TX_WIFI_DMAD_RD);
	}
	spin_unlock_irqrestore(&eng->free_lock, flags);
}
EXPORT_SYMBOL_GPL(zx279132_woe_sync_wifi_tx_done);

void zx279132_woe_ser_enter(u8 band_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	unsigned long rflags;
	u32 st;
	int ret;

	if (!woe || band_idx >= ZX279132_WOE_NUM_ENGINES)
		return;

	eng = &woe->eng[band_idx];
	if (!eng->attached)
		return;

	zx279132_np_offload_flush_port(woe->eth, eng->np_port);
	zx279132_tm_red_set_drop(woe->eth, eng->red_qid, true);

	if (woe->is_v2) {
		spin_lock_irqsave(&woe->rst_lock, rflags);
		woe->ser_global_done = false;
		writel(readl(woe->eth->nppt + NPPT_WOE_GLB_BAND_DROP_EN) |
		       BIT(band_idx),
		       woe->eth->nppt + NPPT_WOE_GLB_BAND_DROP_EN);
		writel(readl(woe->v2_regs + WOE2_TXQM_RING_EN) &
		       ~WOE2_TXQM_BAND_MASK(band_idx, eng->hw_ring),
		       woe->v2_regs + WOE2_TXQM_RING_EN);
		eng->started = false;
		if (!woe->eng[0].started && !woe->eng[1].started)
			writel(0U, woe->v2_regs + WOE2_CTRL);
		spin_unlock_irqrestore(&woe->rst_lock, rflags);
		udelay(50);
		return;
	}

	ret = readl_poll_timeout(eng->regs + WOE_SER_IDLE_STAT, st,
				 (st & 0x37fU) == 0x37fU, 20, 20000);
	if (ret)
		dev_warn(woe->dev, "WOE%u SER idle timeout (0x%08x)\n",
			 band_idx, st);

	eng->started = false;
	writel(0U, eng->regs + WOE_CTRL);
}
EXPORT_SYMBOL_GPL(zx279132_woe_ser_enter);

int zx279132_woe_ser_reset_and_exit(u8 band_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	unsigned long flags, fflags, rflags;

	if (!woe)
		return -ENODEV;
	if (band_idx >= ZX279132_WOE_NUM_ENGINES)
		return -EINVAL;

	eng = &woe->eng[band_idx];
	if (!eng->attached)
		return -ENODEV;

	if (woe->is_v2) {
		if (!woe->ser_global_done) {
			zx_woe2_hw_global_init(woe);
			woe->ser_global_done = true;
		}
		spin_lock_irqsave(&eng->cpu_lock, flags);
		spin_lock_irqsave(&eng->free_lock, fflags);
		eng->started = false;
		zx_woe2_hw_setup_band(eng);
		spin_unlock_irqrestore(&eng->free_lock, fflags);
		spin_unlock_irqrestore(&eng->cpu_lock, flags);

		spin_lock_irqsave(&woe->rst_lock, rflags);
		writel(readl(woe->eth->nppt + NPPT_WOE_GLB_BAND_DROP_EN) &
		       ~BIT(band_idx),
		       woe->eth->nppt + NPPT_WOE_GLB_BAND_DROP_EN);
		spin_unlock_irqrestore(&woe->rst_lock, rflags);
		zx279132_tm_red_set_drop(woe->eth, eng->red_qid, false);
		return 0;
	}

	spin_lock_irqsave(&eng->cpu_lock, flags);
	spin_lock_irqsave(&eng->free_lock, fflags);
	eng->started = false;
	zx_woe1_hw_setup_engine(eng);
	spin_unlock_irqrestore(&eng->free_lock, fflags);
	spin_unlock_irqrestore(&eng->cpu_lock, flags);

	zx279132_tm_red_set_drop(woe->eth, eng->red_qid, false);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279132_woe_ser_reset_and_exit);

/* ---------- DebugFS ---------- */

static int zx_woe_debugfs_show(struct seq_file *m, void *v)
{
	struct zx279132_woe *woe = m->private;
	void __iomem *idm = woe->eth->nppt + NPPT_IDM_BASE;
	int b;

	seq_printf(m, "woe_ddr: is_v2=%u pa=%pa size=0x%zx pcie_bar0=0x%08x rst_ctrl=0x%08x\n",
		   woe->is_v2, &woe->mem_pa, woe->mem_size, woe->pcie_bar0,
		   readl(woe->eth->nppt + NPPT_RST_CTRL));

	if (woe->is_v2) {
		void __iomem *r2 = woe->v2_regs;

		seq_printf(m,
			   "woe2_glb: ctrl=0x%08x rd_by_woe=0x%08x txqm_en=0x%08x ring_band=0x%08x int_st=0x%08x tkpla(rd=%u/%u,wr=%u,paired=%llu,invalid=%llu)\n",
			   readl(r2 + WOE2_CTRL),
			   readl(r2 + WOE2_TX_RD_BY_WOE_CFG),
			   readl(r2 + WOE2_TXQM_RING_EN),
			   readl(r2 + WOE2_TXBM_RING_BAND_MAP),
			   readl(r2 + WOE2_TX_INT_STATUS),
			   woe->tkpla_rd, WOE2_TKPLA_RING_DEPTH,
			   readl(r2 + WOE2_TKPLA_WR), woe->tkpla_paired_cnt,
			   woe->tkpla_invalid_cnt);
	}

	for (b = 0; b < ZX279132_WOE_NUM_ENGINES; b++) {
		struct zx_woe_engine *eng = &woe->eng[b];

		if (woe->is_v2) {
			void __iomem *r2 = woe->v2_regs;
			u8 r = eng->hw_ring;

			seq_printf(m,
				   "WOE%d(v2): attached=%u started=%u np_port=%u hw_ring=%u red_qid=0x%03x trigger_pa=0x%08x irq=%llu\n",
				   b, eng->attached, eng->started, eng->np_port,
				   r, eng->red_qid, eng->trigger_pa, eng->irq_cnt);
			seq_printf(m,
				   "  tokens=%u..%u idm_bp(rd=%u,wr=%u/%u) token_ring(rd=%u,wr=%u/%u) woe_txd(rd=%u,wr=%u/%u)\n",
				   eng->token_start, eng->token_start + eng->depth - 1U,
				   readl(idm + IDM_WOE_BP_RING_RD(b)),
				   readl(idm + IDM_WOE_BP_RING_WR(b)), eng->bp_depth,
				   readl(r2 + WOE2_TOKEN_RING_RD(b)),
				   readl(r2 + WOE2_TOKEN_RING_WR(b)), eng->depth,
				   readl(r2 + WOE2_TXD_RING_RD(r)),
				   readl(r2 + WOE2_TXD_RING_WR(r)), eng->txd_depth);
			seq_printf(m,
				   "  cpu_dmad(rd=%u,wr=%u,sw_wr=%u) wifi_dmad(rd=%u,wr=%u,sw_rd=%u)\n",
				   readl(r2 + WOE2_CPU_DMAD_RD(b)),
				   readl(r2 + WOE2_CPU_DMAD_WR(b)), eng->cpu_sw_wr,
				   readl(r2 + WOE2_WIFI_DMAD_RD(r)),
				   readl(r2 + WOE2_WIFI_DMAD_WR(r)), eng->wifi_dmad_rd);
			seq_printf(m,
				   "  stats: hw_tx_done=%llu cpu_tx_done=%llu tokens_freed=%llu tkpla_miss=%llu cpu_kicks=%llu\n",
				   eng->hw_offload_tx_done, eng->cpu_slow_tx_done,
				   eng->tokens_freed, eng->tkpla_miss_cnt,
				   eng->cpu_kick_cnt);

			if (eng->attached && eng->hw_offload_tx_done > 0) {
				u32 txd_wr = readl(r2 + WOE2_TXD_RING_WR(r));
				u32 last_idx = ((txd_wr < eng->txd_depth && txd_wr > 0U) ?
						txd_wr : eng->txd_depth) - 1U;
				const __le32 *txd = eng->woe_txd_va +
						    (size_t)last_idx * WOE_TXD_ENTRY_SIZE;
				u32 pay_pa = le32_to_cpu(txd[10]);
				u32 j;

				dma_rmb();
				seq_printf(m, "  last_txd[%u]:", last_idx);
				for (j = 0; j < WOE_TXD_ENTRY_SIZE / 4U; j++)
					seq_printf(m, " %08x", le32_to_cpu(txd[j]));
				seq_putc(m, '\n');

				if (pay_pa >= (u32)eng->payload_pa &&
				    (size_t)(pay_pa - (u32)eng->payload_pa) + 32U <=
				    (size_t)eng->bp_depth * WOE_PAYLOAD_BUF_SIZE) {
					const u8 *pay = eng->payload_va +
							(pay_pa - (u32)eng->payload_pa);

					seq_printf(m, "  last_pay[32]: %32ph\n", pay);
				}
			}
			continue;
		}

		{
			void __iomem *r = eng->regs;

			seq_printf(m,
				   "WOE%d: attached=%u started=%u np_port=%u ctrl=0x%08x state_900=0x%08x trigger_pa=0x%08x irq=%llu\n",
				   b, eng->attached, eng->started, eng->np_port,
				   readl(r + WOE_CTRL), readl(r + WOE_SER_IDLE_STAT),
				   eng->trigger_pa, eng->irq_cnt);
			seq_printf(m,
				   "  tokens=%u..%u buf_ring(rd=%u,wr=%u/%u) token_ring(rd=%u,wr=%u/%u) woe_txd(rd=%u,wr=%u/%u)\n",
				   eng->token_start, eng->token_start + eng->depth - 1U,
				   readl(r + WOE_TX_BUF_RING_RD),
				   readl(r + WOE_TX_BUF_RING_WR), eng->depth,
				   readl(r + WOE_TX_TOKEN_RING_RD),
				   readl(r + WOE_TX_TOKEN_RING_WR), eng->depth,
				   readl(r + WOE_TX_TXD_RING_RD),
				   readl(r + WOE_TX_TXD_RING_WR), eng->depth);
			seq_printf(m,
				   "  cpu_dmad(rd=%u,wr=%u,sw_wr=%u) wifi_dmad(rd=%u,wr=%u,sw_rd=%u) ext_dmad(rd=%u,wr=%u)\n",
				   readl(r + WOE_TX_CPU_DMAD_RD),
				   readl(r + WOE_TX_CPU_DMAD_WR), eng->cpu_sw_wr,
				   readl(r + WOE_TX_WIFI_DMAD_RD),
				   readl(r + WOE_TX_WIFI_DMAD_WR), eng->wifi_dmad_rd,
				   readl(r + WOE_TX_EXT_DMAD_RD),
				   readl(r + WOE_TX_EXT_DMAD_WR));
			seq_printf(m,
				   "  stats: hw_tx_done=%llu cpu_tx_done=%llu tokens_freed=%llu cpu_kicks=%llu\n",
				   eng->hw_offload_tx_done, eng->cpu_slow_tx_done,
				   eng->tokens_freed, eng->cpu_kick_cnt);

			if (eng->attached && eng->hw_offload_tx_done > 0) {
				u32 txd_wr = readl(r + WOE_TX_TXD_RING_WR);
				u32 last_idx = ((txd_wr < eng->depth && txd_wr > 0U) ?
						txd_wr : eng->depth) - 1U;
				const struct zx_woe_dmad *ed = &eng->ext_dmad_va[last_idx];
				const __le32 *txd = eng->woe_txd_va +
						    (size_t)last_idx * WOE_TXD_ENTRY_SIZE;
				u32 pay_pa = le32_to_cpu(ed->buf1);
				u32 j;

				dma_rmb();
				seq_printf(m,
					   "  last[%u]: ext_dmad=(%08x %08x %08x %08x)\n",
					   last_idx, le32_to_cpu(ed->buf0),
					   le32_to_cpu(ed->ctrl), pay_pa,
					   le32_to_cpu(ed->info));
				seq_printf(m, "  last_txd:");
				for (j = 0; j < WOE_TXD_ENTRY_SIZE / 4U; j++)
					seq_printf(m, " %08x", le32_to_cpu(txd[j]));
				seq_putc(m, '\n');

				if (pay_pa >= (u32)eng->payload_pa &&
				    (size_t)(pay_pa - (u32)eng->payload_pa) + 32U <=
				    (size_t)eng->depth * WOE_PAYLOAD_BUF_SIZE) {
					const u8 *pay = eng->payload_va +
							(pay_pa - (u32)eng->payload_pa);

					seq_printf(m, "  last_pay[32]: %32ph\n", pay);
				}
			}
		}
	}

	return 0;
}
DEFINE_SHOW_ATTRIBUTE(zx_woe_debugfs);

static size_t zx_woe_carve_engine(struct zx_woe_engine *eng, void *base_va,
				  phys_addr_t base_pa, size_t off)
{
	off = ALIGN(off, PAGE_SIZE);
	eng->wifi_dmad_va = base_va + off;
	eng->wifi_dmad_pa = base_pa + off;
	off = ALIGN(off + ZX279132_WOE_WIFI_DMAD_DEPTH * sizeof(struct zx_woe_dmad),
		    PAGE_SIZE);

	if (!eng->woe->is_v2) {
		eng->ext_dmad_va = base_va + off;
		eng->ext_dmad_pa = base_pa + off;
		off = ALIGN(off + eng->depth * sizeof(struct zx_woe_dmad),
			    PAGE_SIZE);
	}

	eng->cpu_dmad_va = base_va + off;
	eng->cpu_dmad_pa = base_pa + off;
	off = ALIGN(off + ZX279132_WOE_CPU_DMAD_DEPTH * sizeof(struct zx_woe_dmad),
		    PAGE_SIZE);

	eng->woe_txd_va = base_va + off;
	eng->woe_txd_pa = base_pa + off;
	off = ALIGN(off + eng->txd_depth * WOE_TXD_ENTRY_SIZE, PAGE_SIZE);

	eng->buf_ring_va = base_va + off;
	eng->buf_ring_pa = base_pa + off;
	off = ALIGN(off + eng->bp_depth * sizeof(__le32), PAGE_SIZE);

	eng->token_ring_va = base_va + off;
	eng->token_ring_pa = base_pa + off;
	off = ALIGN(off + eng->depth * sizeof(__le16), PAGE_SIZE);

	eng->payload_va = base_va + off;
	eng->payload_pa = base_pa + off;
	off = ALIGN(off + eng->bp_depth * WOE_PAYLOAD_BUF_SIZE, PAGE_SIZE);

	return off;
}

int zx279132_woe_init(struct zx279132_eth *eth, struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *mem_np;
	struct resource res;
	struct zx279132_woe *woe;
	struct dentry *dbg_dir;
	size_t off = 0;
	int i, ret, v2_irq;

	if (!woe_enable)
		return -ENODEV;

	mem_np = of_parse_phandle(dev->of_node, "memory-region", 1);
	if (!mem_np)
		return -ENODEV;

	ret = of_address_to_resource(mem_np, 0, &res);
	of_node_put(mem_np);
	if (ret)
		return ret;

	if (resource_size(&res) < 16U * 1024U * 1024U ||
	    upper_32_bits(res.end)) {
		dev_err(dev, "invalid woe-ddr region %pR\n", &res);
		return -EINVAL;
	}

	woe = devm_kzalloc(dev, sizeof(*woe), GFP_KERNEL);
	if (!woe)
		return -ENOMEM;

	woe->eth = eth;
	woe->dev = dev;
	woe->is_v2 = eth->is_zx279133;
	spin_lock_init(&woe->rst_lock);
	spin_lock_init(&woe->tkpla_lock);
	woe->mem_pa = res.start;
	woe->mem_size = resource_size(&res);

	if (of_property_read_u32(dev->of_node, "zte,woe-pcie-bar0",
				 &woe->pcie_bar0))
		woe->pcie_bar0 = woe->is_v2 ? 0x30200000U : 0x20000000U;

	woe->mem_va = devm_memremap(dev, woe->mem_pa, woe->mem_size,
				    MEMREMAP_WC);
	if (IS_ERR(woe->mem_va)) {
		dev_err(dev, "devm_memremap woe-ddr failed: %ld\n",
			PTR_ERR(woe->mem_va));
		return PTR_ERR(woe->mem_va);
	}

	if (woe->is_v2) {
		woe->v2_regs = eth->nppt + NPPT_WOE2_BASE;
		woe->tkpla_va = woe->mem_va + off;
		woe->tkpla_pa = woe->mem_pa + off;
		off = ALIGN(off + WOE2_TKPLA_RING_DEPTH *
			    sizeof(struct zx_woe2_tkpla_entry), PAGE_SIZE);
	}

	for (i = 0; i < ZX279132_WOE_NUM_ENGINES; i++) {
		struct zx_woe_engine *eng = &woe->eng[i];

		eng->woe = woe;
		eng->band = i;
		eng->depth = (i == 0) ? ZX279132_WOE0_TOKEN_SIZE :
					ZX279132_WOE1_TOKEN_SIZE;
		eng->token_start = (i == 0) ? ZX279132_WOE0_TOKEN_START :
					      ZX279132_WOE1_TOKEN_START;

		if (woe->is_v2) {
			eng->regs = woe->v2_regs;
			eng->hw_ring = (i == 0) ? 0U : 2U;
			eng->np_port = (i == 0) ? ZX279133_WOE_NP_PORT0 :
						  ZX279133_WOE_NP_PORT1;
			eng->red_qid = 0x187U + eng->hw_ring;
			eng->rst_bit = NPPT_RST_WOE0;
			eng->bp_depth = (i == 0) ? WOE2_BP0_DEPTH : WOE2_BP1_DEPTH;
			eng->txd_depth = WOE2_TXD_DEPTH;
		} else {
			eng->regs = eth->nppt + (i == 0 ? NPPT_WOE0_BASE : NPPT_WOE1_BASE);
			eng->hw_ring = i;
			eng->np_port = (i == 0) ? ZX279132_WOE_NP_PORT0 :
						  ZX279132_WOE_NP_PORT1;
			eng->red_qid = WOE_RED_QID_BASE + i;
			eng->rst_bit = (i == 0) ? NPPT_RST_WOE0 : NPPT_RST_WOE1;
			eng->bp_depth = eng->depth;
			eng->txd_depth = eng->depth;
		}

		spin_lock_init(&eng->cpu_lock);
		spin_lock_init(&eng->free_lock);

		eng->token_pa_map = devm_kcalloc(dev, eng->depth, sizeof(u32),
						 GFP_KERNEL);
		if (!eng->token_pa_map)
			return -ENOMEM;

		off = zx_woe_carve_engine(eng, woe->mem_va, woe->mem_pa, off);
		if (off > woe->mem_size) {
			dev_err(dev, "woe-ddr too small (need %zu > %zu)\n",
				off, woe->mem_size);
			return -ENOSPC;
		}

		if (!woe->is_v2) {
			const char *irq_name = (i == 0) ? "woe0_tx" : "woe1_tx";

			eng->tx_irq = platform_get_irq_byname(pdev, irq_name);
			if (eng->tx_irq < 0)
				return eng->tx_irq;

			ret = devm_request_irq(dev, eng->tx_irq, zx_woe1_tx_irq,
					       0, irq_name, eng);
			if (ret) {
				dev_err(dev, "request irq %s (%d) failed: %d\n",
					irq_name, eng->tx_irq, ret);
				return ret;
			}

			/* Release active-low reset cleanly until mt76 attaches */
			zx_woe_pulse_reset_bit(woe, eng->rst_bit);
			writel(0U, eng->regs + WOE_CTRL);
		}
	}

	if (woe->is_v2) {
		tasklet_setup(&woe->tkpla_tasklet, zx_woe2_tkpla_tasklet);
		zx_woe2_hw_global_init(woe);

		v2_irq = platform_get_irq_byname(pdev, "woe0_tx");
		if (v2_irq < 0)
			return v2_irq;
		woe->eng[0].tx_irq = v2_irq;
		woe->eng[1].tx_irq = v2_irq;

		ret = devm_request_irq(dev, v2_irq, zx_woe2_tx_irq, 0,
				       "woe0_tx", woe);
		if (ret) {
			dev_err(dev, "request irq woe0_tx (%d) failed: %d\n",
				v2_irq, ret);
			return ret;
		}
	}

	dbg_dir = zx279132_np_offload_get_dbg_dir(eth);
	if (!IS_ERR_OR_NULL(dbg_dir))
		woe->dbg_woe = debugfs_create_file("woe", 0444, dbg_dir,
						   woe, &zx_woe_debugfs_fops);

	eth->woe = woe;
	WRITE_ONCE(zx_woe_singleton, woe);

	dev_info(dev,
		 "%s dual WOE%s ready: woe-ddr=%pa (used %zu / %zu B), pcie_bar0=0x%08x\n",
		 woe->is_v2 ? "ZX279133" : "ZX279132",
		 woe->is_v2 ? " v2" : "", &woe->mem_pa, off, woe->mem_size,
		 woe->pcie_bar0);
	return 0;
}

void zx279132_woe_exit(struct zx279132_eth *eth)
{
	struct zx279132_woe *woe = eth ? eth->woe : NULL;
	int i;

	if (!woe)
		return;

	for (i = 0; i < ZX279132_WOE_NUM_ENGINES; i++)
		zx279132_woe_detach_band(i);

	if (woe->is_v2) {
		unsigned long rflags;

		spin_lock_irqsave(&woe->rst_lock, rflags);
		writel(0U, woe->v2_regs + WOE2_TX_INT_EN);
		spin_unlock_irqrestore(&woe->rst_lock, rflags);
		tasklet_kill(&woe->tkpla_tasklet);
	}

	WRITE_ONCE(zx_woe_singleton, NULL);
	synchronize_rcu();

	debugfs_remove(woe->dbg_woe);
	eth->woe = NULL;
}
