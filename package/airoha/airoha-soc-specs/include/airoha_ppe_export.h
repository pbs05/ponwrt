/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Cross-module hook implemented by kmod-airoha-ppe-ext and called by
 * kmod-airoha-xpon during the seven-step T-CONT retirement sequence.
 */
#ifndef AIROHA_PPE_EXPORT_H
#define AIROHA_PPE_EXPORT_H

#include <linux/types.h>

/*
 * Atomically invalidate every FOE entry bound to tcont_channel on every
 * present PPE, flush the PPE cache, and return the number of entries
 * invalidated through evicted (which may be NULL).
 *
 * The caller must have closed the QDMA1 channel first.  Returns 0 when all
 * invalidations were accepted, -ENODEV if the PPE driver is absent, or a
 * negative errno on a hardware timeout.
 */
int airoha_ppe_evict_tcont(u8 tcont_channel, u32 *evicted);

/* Number of valid entries in the SRAM and DRAM tables, for diagnostics. */
u32 airoha_ppe_entries_used(u32 *sram_used, u32 *dram_used);

#endif /* AIROHA_PPE_EXPORT_H */