/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Clean-room host dataplane contract between the thin Linux mainline
 * airoha_soc_bus export and out-of-tree WFO modules (airoha-758x-wfo).
 *
 * Mirrors airoha_xpon_contract.h: RCU-protected, zero runtime overhead when
 * no Wi-Fi offload module is loaded (headless PON prototypes).
 */
#ifndef AIROHA_WFO_CONTRACT_H
#define AIROHA_WFO_CONTRACT_H

#ifdef __KERNEL__
#include <linux/types.h>
#include <linux/dma-mapping.h>
#else
#include <stdint.h>
typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t dma_addr_t;
#endif

#define AIROHA_WFO_DP_ABI_VERSION 0x20261219U

enum airoha_wfo_backend_family {
	AIROHA_WFO_BACKEND_NONE    = 0,
	AIROHA_WFO_BACKEND_GENERIC = 1,
	AIROHA_WFO_BACKEND_KITE    = 2, /* MT7916 / MT7996 */
	AIROHA_WFO_BACKEND_EAGLE   = 3, /* MT7991 / MT7992 / MT7993 */
};

struct airoha_wfo_dp_ops {
	u32 abi_version;
	enum airoha_wfo_backend_family backend_family;
	u32 caps;

	int (*sta_add)(u16 wcid, u32 flags, u32 limit_frames);
	int (*sta_del)(u16 wcid);
	int (*tx_done)(u16 wcid, u32 frames);
	int (*tx_submit)(u16 wcid, u32 cookie, dma_addr_t data,
			 u32 len, u32 flags);
	int (*rx_submit)(u16 wcid, u32 cookie, dma_addr_t data,
			 u32 len, u32 flags);
	u32 (*get_caps)(void);
};

#endif /* AIROHA_WFO_CONTRACT_H */
