// SPDX-License-Identifier: GPL-2.0-only
/*
 * ZTE ZX279132 Dual Wi-Fi Offload Engine (WOE0 @ 0x19200000, WOE1 @ 0x19240000)
 * Bridges NP PPU Hardware Fastpath (ports 49/50) with upstream MT7916 (mt76).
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

/* WOE MMIO register offsets */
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

#define WOE_CTRL_ENABLE_TX		(BIT(0) | BIT(2))
#define WOE_TXD_ENTRY_SIZE		76U
#define WOE_PAYLOAD_BUF_SIZE		2048U
#define WOE_RED_QID_BASE		377U	/* 0x179 (WOE0), 0x17a (WOE1) */

struct zx_woe_dmad {
	__le32 buf0;
	__le32 ctrl;
	__le32 buf1;
	__le32 info;
} __packed;

struct zx_woe_engine {
	struct zx279132_woe *woe;
	void __iomem *regs;
	u8 band;
	u32 rst_bit;
	int tx_irq;

	u32 depth;		/* buf_ring / token_ring / ext_dmad / woe_txd depth */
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

	__le32 *buf_ring_va;
	dma_addr_t buf_ring_pa;

	__le16 *token_ring_va;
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
};

struct zx279132_woe {
	struct zx279132_eth *eth;
	struct device *dev;
	spinlock_t rst_lock;

	void *mem_va;
	phys_addr_t mem_pa;
	size_t mem_size;
	u32 pcie_bar0;

	struct zx_woe_engine eng[ZX279132_WOE_NUM_ENGINES];
	struct dentry *dbg_woe;
};

static struct zx279132_woe *zx_woe_singleton;

static void zx_woe_pulse_reset(struct zx_woe_engine *eng)
{
	struct zx279132_woe *woe = eng->woe;
	void __iomem *rst_reg = woe->eth->nppt + NPPT_RST_CTRL;
	unsigned long flags;
	u32 v;

	/* NPPT_RST_CTRL bits BIT(24) / BIT(26) are ACTIVE-LOW (0=reset, 1=run) */
	spin_lock_irqsave(&woe->rst_lock, flags);
	v = readl(rst_reg);
	writel(v & ~eng->rst_bit, rst_reg);
	spin_unlock_irqrestore(&woe->rst_lock, flags);

	udelay(50);

	spin_lock_irqsave(&woe->rst_lock, flags);
	v = readl(rst_reg);
	writel(v | eng->rst_bit, rst_reg);
	spin_unlock_irqrestore(&woe->rst_lock, flags);

	udelay(50);
}

static void zx_woe_hw_setup_engine(struct zx_woe_engine *eng)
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

	zx_woe_pulse_reset(eng);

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

static irqreturn_t zx_woe_tx_irq(int irq, void *dev_id)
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
	zx_woe_hw_setup_engine(eng);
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
		 "WOE%u attached: trigger=0x%08x tokens=%u..%u depth=%u wifi_dmad=0x%08x cpu_dmad=0x%08x\n",
		 band_idx, eng->trigger_pa, eng->token_start,
		 eng->token_start + eng->depth - 1U, eng->depth,
		 (u32)eng->wifi_dmad_pa, (u32)eng->cpu_dmad_pa);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279132_woe_attach_band);

int zx279132_woe_start_band(u8 band_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	unsigned long flags;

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
	/* tx_en | woe_en = 0x5; keep rx_en = 0 so mt76 NAPI RX stays active */
	writel(WOE_CTRL_ENABLE_TX, eng->regs + WOE_CTRL);
	eng->started = true;
	spin_unlock_irqrestore(&eng->cpu_lock, flags);

	dev_info(woe->dev, "WOE%u started (ctrl=0x%08x)\n",
		 band_idx, readl(eng->regs + WOE_CTRL));
	return 0;
}
EXPORT_SYMBOL_GPL(zx279132_woe_start_band);

void zx279132_woe_stop_band(u8 band_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	unsigned long flags;

	if (!woe || band_idx >= ZX279132_WOE_NUM_ENGINES)
		return;

	zx279132_np_offload_flush_port(woe->eth,
				       ZX279132_WOE_NP_PORT0 + band_idx);

	eng = &woe->eng[band_idx];
	spin_lock_irqsave(&eng->cpu_lock, flags);
	eng->started = false;
	writel(0U, eng->regs + WOE_CTRL);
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
	unsigned long flags;
	u32 hw_rd, hw_wr;

	if (unlikely(!woe || band_idx >= ZX279132_WOE_NUM_ENGINES))
		return;

	eng = &woe->eng[band_idx];
	dma_wmb();

	spin_lock_irqsave(&eng->cpu_lock, flags);
	eng->cpu_sw_wr = cpu_wr_idx % ZX279132_WOE_CPU_DMAD_DEPTH;
	hw_rd = readl(eng->regs + WOE_TX_CPU_DMAD_RD);
	hw_wr = readl(eng->regs + WOE_TX_CPU_DMAD_WR);
	writel(hw_rd, eng->regs + WOE_TX_CPU_DMAD_RD_ACK);
	if (hw_wr == hw_rd && eng->cpu_sw_wr != hw_wr)
		writel(eng->cpu_sw_wr, eng->regs + WOE_TX_CPU_DMAD_WR);
	eng->cpu_kick_cnt++;
	spin_unlock_irqrestore(&eng->cpu_lock, flags);
}
EXPORT_SYMBOL_GPL(zx279132_woe_kick_cpu_tx);

u32 zx279132_woe_read_cpu_dma_idx(u8 band_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	unsigned long flags;
	u32 hw_rd, hw_wr;

	if (unlikely(!woe || band_idx >= ZX279132_WOE_NUM_ENGINES))
		return 0;

	eng = &woe->eng[band_idx];
	spin_lock_irqsave(&eng->cpu_lock, flags);
	hw_rd = readl(eng->regs + WOE_TX_CPU_DMAD_RD);
	writel(hw_rd, eng->regs + WOE_TX_CPU_DMAD_RD_ACK);
	hw_wr = readl(eng->regs + WOE_TX_CPU_DMAD_WR);
	if (hw_wr == hw_rd && eng->cpu_sw_wr != hw_wr)
		writel(eng->cpu_sw_wr, eng->regs + WOE_TX_CPU_DMAD_WR);
	spin_unlock_irqrestore(&eng->cpu_lock, flags);

	return hw_rd;
}
EXPORT_SYMBOL_GPL(zx279132_woe_read_cpu_dma_idx);

static void zx_woe_free_token_locked(struct zx_woe_engine *eng, u16 token)
{
	u32 rel = token - eng->token_start;
	u32 freed_pa;

	if (unlikely(rel >= eng->depth || !eng->token_pa_map[rel]))
		return;

	freed_pa = eng->token_pa_map[rel];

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

void zx279132_woe_tx_free_tokens(const u16 *tokens, int count)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng0, *eng1;
	bool touched0 = false, touched1 = false;
	unsigned long flags;
	int i;

	if (unlikely(!woe || !tokens || count <= 0))
		return;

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
				dma_wmb();
				writel(eng0->buf_sw_wr, eng0->regs + WOE_TX_BUF_RING_WR);
				writel(eng0->token_sw_wr, eng0->regs + WOE_TX_TOKEN_RING_WR);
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
			dma_wmb();
			writel(eng0->buf_sw_wr, eng0->regs + WOE_TX_BUF_RING_WR);
			writel(eng0->token_sw_wr, eng0->regs + WOE_TX_TOKEN_RING_WR);
			spin_unlock_irqrestore(&eng0->free_lock, flags);
			touched0 = false;
		} else if (touched1 && (i + 1 == count ||
			   tokens[i + 1] < eng1->token_start ||
			   tokens[i + 1] >= eng1->token_start + eng1->depth)) {
			dma_wmb();
			writel(eng1->buf_sw_wr, eng1->regs + WOE_TX_BUF_RING_WR);
			writel(eng1->token_sw_wr, eng1->regs + WOE_TX_TOKEN_RING_WR);
			spin_unlock_irqrestore(&eng1->free_lock, flags);
			touched1 = false;
		}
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
	txd_end = txd_start + eng->depth * WOE_TXD_ENTRY_SIZE;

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
			if (eng->woe_txd_rd >= eng->depth)
				eng->woe_txd_rd = 0U;
			eng->hw_offload_tx_done++;
		} else {
			eng->cpu_slow_tx_done++;
		}

		eng->wifi_dmad_rd++;
		if (eng->wifi_dmad_rd >= ZX279132_WOE_WIFI_DMAD_DEPTH)
			eng->wifi_dmad_rd = 0U;
	}

	writel(eng->woe_txd_rd, eng->regs + WOE_TX_TXD_RING_RD);
	writel(eng->wifi_dmad_rd, eng->regs + WOE_TX_WIFI_DMAD_RD);
	spin_unlock_irqrestore(&eng->free_lock, flags);
}
EXPORT_SYMBOL_GPL(zx279132_woe_sync_wifi_tx_done);

void zx279132_woe_ser_enter(u8 band_idx)
{
	struct zx279132_woe *woe = READ_ONCE(zx_woe_singleton);
	struct zx_woe_engine *eng;
	u32 st;
	int ret;

	if (!woe || band_idx >= ZX279132_WOE_NUM_ENGINES)
		return;

	eng = &woe->eng[band_idx];
	if (!eng->attached)
		return;

	zx279132_np_offload_flush_port(woe->eth,
				       ZX279132_WOE_NP_PORT0 + band_idx);
	zx279132_tm_red_set_drop(woe->eth, WOE_RED_QID_BASE + band_idx, true);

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
	unsigned long flags, fflags;

	if (!woe)
		return -ENODEV;
	if (band_idx >= ZX279132_WOE_NUM_ENGINES)
		return -EINVAL;

	eng = &woe->eng[band_idx];
	if (!eng->attached)
		return -ENODEV;

	spin_lock_irqsave(&eng->cpu_lock, flags);
	spin_lock_irqsave(&eng->free_lock, fflags);
	eng->started = false;
	zx_woe_hw_setup_engine(eng);
	spin_unlock_irqrestore(&eng->free_lock, fflags);
	spin_unlock_irqrestore(&eng->cpu_lock, flags);

	zx279132_tm_red_set_drop(woe->eth, WOE_RED_QID_BASE + band_idx, false);
	return 0;
}
EXPORT_SYMBOL_GPL(zx279132_woe_ser_reset_and_exit);

static int zx_woe_debugfs_show(struct seq_file *m, void *v)
{
	struct zx279132_woe *woe = m->private;
	int b;

	seq_printf(m, "woe_ddr: pa=%pa size=0x%zx pcie_bar0=0x%08x rst_ctrl=0x%08x\n",
		   &woe->mem_pa, woe->mem_size, woe->pcie_bar0,
		   readl(woe->eth->nppt + NPPT_RST_CTRL));

	for (b = 0; b < ZX279132_WOE_NUM_ENGINES; b++) {
		struct zx_woe_engine *eng = &woe->eng[b];
		void __iomem *r = eng->regs;

		seq_printf(m,
			   "WOE%d: attached=%u started=%u np_port=%u ctrl=0x%08x state_900=0x%08x trigger_pa=0x%08x irq=%llu\n",
			   b, eng->attached, eng->started,
			   ZX279132_WOE_NP_PORT0 + b,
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

	eng->ext_dmad_va = base_va + off;
	eng->ext_dmad_pa = base_pa + off;
	off = ALIGN(off + eng->depth * sizeof(struct zx_woe_dmad), PAGE_SIZE);

	eng->cpu_dmad_va = base_va + off;
	eng->cpu_dmad_pa = base_pa + off;
	off = ALIGN(off + ZX279132_WOE_CPU_DMAD_DEPTH * sizeof(struct zx_woe_dmad),
		    PAGE_SIZE);

	eng->woe_txd_va = base_va + off;
	eng->woe_txd_pa = base_pa + off;
	off = ALIGN(off + eng->depth * WOE_TXD_ENTRY_SIZE, PAGE_SIZE);

	eng->buf_ring_va = base_va + off;
	eng->buf_ring_pa = base_pa + off;
	off = ALIGN(off + eng->depth * sizeof(__le32), PAGE_SIZE);

	eng->token_ring_va = base_va + off;
	eng->token_ring_pa = base_pa + off;
	off = ALIGN(off + eng->depth * sizeof(__le16), PAGE_SIZE);

	eng->payload_va = base_va + off;
	eng->payload_pa = base_pa + off;
	off = ALIGN(off + eng->depth * WOE_PAYLOAD_BUF_SIZE, PAGE_SIZE);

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
	int i, ret;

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
	spin_lock_init(&woe->rst_lock);
	woe->mem_pa = res.start;
	woe->mem_size = resource_size(&res);

	if (of_property_read_u32(dev->of_node, "zte,woe-pcie-bar0",
				 &woe->pcie_bar0))
		woe->pcie_bar0 = 0x20000000U;

	woe->mem_va = devm_memremap(dev, woe->mem_pa, woe->mem_size,
				    MEMREMAP_WC);
	if (IS_ERR(woe->mem_va)) {
		dev_err(dev, "devm_memremap woe-ddr failed: %ld\n",
			PTR_ERR(woe->mem_va));
		return PTR_ERR(woe->mem_va);
	}

	for (i = 0; i < ZX279132_WOE_NUM_ENGINES; i++) {
		struct zx_woe_engine *eng = &woe->eng[i];
		const char *irq_name = (i == 0) ? "woe0_tx" : "woe1_tx";

		eng->woe = woe;
		eng->band = i;
		eng->regs = eth->nppt + (i == 0 ? NPPT_WOE0_BASE : NPPT_WOE1_BASE);
		eng->rst_bit = (i == 0) ? NPPT_RST_WOE0 : NPPT_RST_WOE1;
		eng->depth = (i == 0) ? ZX279132_WOE0_TOKEN_SIZE :
					ZX279132_WOE1_TOKEN_SIZE;
		eng->token_start = (i == 0) ? ZX279132_WOE0_TOKEN_START :
					      ZX279132_WOE1_TOKEN_START;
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

		eng->tx_irq = platform_get_irq_byname(pdev, irq_name);
		if (eng->tx_irq < 0)
			return eng->tx_irq;

		ret = devm_request_irq(dev, eng->tx_irq, zx_woe_tx_irq, 0,
				       irq_name, eng);
		if (ret) {
			dev_err(dev, "request irq %s (%d) failed: %d\n",
				irq_name, eng->tx_irq, ret);
			return ret;
		}

		/* Release active-high reset cleanly and keep CTRL disabled until mt76 attaches */
		zx_woe_pulse_reset(eng);
		writel(0U, eng->regs + WOE_CTRL);
	}

	dbg_dir = zx279132_np_offload_get_dbg_dir(eth);
	if (!IS_ERR_OR_NULL(dbg_dir))
		woe->dbg_woe = debugfs_create_file("woe", 0444, dbg_dir,
						   woe, &zx_woe_debugfs_fops);

	eth->woe = woe;
	WRITE_ONCE(zx_woe_singleton, woe);

	dev_info(dev,
		 "ZX279132 dual WOE ready: woe-ddr=%pa (used %zu / %zu B), pcie_bar0=0x%08x\n",
		 &woe->mem_pa, off, woe->mem_size, woe->pcie_bar0);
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

	WRITE_ONCE(zx_woe_singleton, NULL);
	synchronize_rcu();

	debugfs_remove(woe->dbg_woe);
	eth->woe = NULL;
}
