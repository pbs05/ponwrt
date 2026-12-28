/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Cross-module kernel RPC exports implemented by kmod-airoha-npu and
 * consumed via symbol_get() by sibling clean-room modules (e.g.
 * kmod-airoha-dpi) so callers remain decoupled when OpenNPU is absent.
 */
#ifndef AIROHA_NPU_EXPORT_H
#define AIROHA_NPU_EXPORT_H

#include <linux/types.h>

/*
 * Synchronous Host->NPU mailbox RPC (process context ONLY; may sleep).
 * Sends tx_len (<= 240) bytes from tx_payload to @hart/@func_id/@opcode.
 * When rx_payload != NULL and rx_cap > 0, copies up to rx_cap bytes from
 * the firmware reply payload (clamped to slot->payload_bytes) and optionally
 * writes the actual firmware payload_bytes to *rx_len.
 * Returns 0 on mailbox completion, -ENODEV if NPU is absent/offline,
 * -EMSGSIZE on oversize tx_len, or -ETIMEDOUT / -EPROTO on transport fault.
 */
int airoha_npu_mbox_rpc(unsigned int hart, u8 func_id, u32 opcode,
			const void *tx_payload, u32 tx_len,
			void *rx_payload, u32 rx_cap, u32 *rx_len,
			u32 *ret_status);

/*
 * Return the first online hart index (0..7) currently assigned to @role
 * (enum airoha_npu_role), or -ENODEV if no online hart holds that role.
 */
int airoha_npu_find_hart_by_role(u32 role);

#endif /* AIROHA_NPU_EXPORT_H */
