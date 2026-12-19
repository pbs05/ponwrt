/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __LINUX_SOC_ZTE_ZX279132_WOE_H
#define __LINUX_SOC_ZTE_ZX279132_WOE_H

#include <linux/errno.h>
#include <linux/types.h>

#define ZX279132_WOE_NUM_ENGINES	2U

/* Token partitioning matching MT7916 WA (MT7915_TOKEN_SIZE = 8192):
 *   0 .. 1023    : CPU mt76 software tokens
 *   1024 .. 3071 : WOE0 (Band 0 / 2.4 GHz, WFDMA0 Ring 18)
 *   3072 .. 7167 : WOE1 (Band 1 / 5 GHz, WFDMA0 Ring 19)
 */
#define ZX279132_WOE_SW_TOKEN_SIZE	1024U
#define ZX279132_WOE0_TOKEN_START	1024U
#define ZX279132_WOE0_TOKEN_SIZE	2048U
#define ZX279132_WOE1_TOKEN_START	3072U
#define ZX279132_WOE1_TOKEN_SIZE	4096U

#define ZX279132_WOE_CPU_DMAD_DEPTH	1024U
#define ZX279132_WOE_WIFI_DMAD_DEPTH	2048U

#define ZX279132_WOE_NP_PORT0		49U
#define ZX279132_WOE_NP_PORT1		50U
#define ZX279132_WOE_EG_QID0		0x191U
#define ZX279132_WOE_EG_QID1		0x192U

#define ZX279133_WOE_NP_PORT0		49U
#define ZX279133_WOE_NP_PORT1		50U
#define ZX279133_WOE_EG_QID0		0x1b1U
#define ZX279133_WOE_EG_QID1		0x1b3U

struct zx279132_woe_ring_info {
	void *cpu_dmad_va;
	dma_addr_t cpu_dmad_pa;
	u32 cpu_dmad_depth;
	void *wifi_dmad_va;
	dma_addr_t wifi_dmad_pa;
	u32 wifi_dmad_depth;
	u32 token_start;
	u32 token_size;
};

#if IS_ENABLED(CONFIG_ZX279132_ETH)
bool zx279132_woe_available(void);
int zx279132_woe_attach_band(u8 band_idx, u32 wfdma_cpu_idx_offset,
			     struct zx279132_woe_ring_info *out);
int zx279132_woe_start_band(u8 band_idx);
void zx279132_woe_stop_band(u8 band_idx);
void zx279132_woe_detach_band(u8 band_idx);
void zx279132_woe_kick_cpu_tx(u8 band_idx, u32 cpu_wr_idx);
u32 zx279132_woe_read_cpu_dma_idx(u8 band_idx);
void zx279132_woe_tx_free_tokens(const u16 *tokens, int count);
void zx279132_woe_sync_wifi_tx_done(u8 band_idx, u32 wifi_dma_idx);
void zx279132_woe_ser_enter(u8 band_idx);
int zx279132_woe_ser_reset_and_exit(u8 band_idx);
#else
static inline bool zx279132_woe_available(void)
{
	return false;
}

static inline int zx279132_woe_attach_band(u8 band_idx,
					   u32 wfdma_cpu_idx_offset,
					   struct zx279132_woe_ring_info *out)
{
	return -ENODEV;
}

static inline int zx279132_woe_start_band(u8 band_idx)
{
	return -ENODEV;
}

static inline void zx279132_woe_stop_band(u8 band_idx)
{
}

static inline void zx279132_woe_detach_band(u8 band_idx)
{
}

static inline void zx279132_woe_kick_cpu_tx(u8 band_idx, u32 cpu_wr_idx)
{
}

static inline u32 zx279132_woe_read_cpu_dma_idx(u8 band_idx)
{
	return 0;
}

static inline void zx279132_woe_tx_free_tokens(const u16 *tokens, int count)
{
}

static inline void zx279132_woe_sync_wifi_tx_done(u8 band_idx, u32 wifi_dma_idx)
{
}

static inline void zx279132_woe_ser_enter(u8 band_idx)
{
}

static inline int zx279132_woe_ser_reset_and_exit(u8 band_idx)
{
	return -ENODEV;
}
#endif

#endif /* __LINUX_SOC_ZTE_ZX279132_WOE_H */
