/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * Absolute offsets of the WFO sub-region inside the OpenNPU 64 KiB shared
 * SRAM (0x1e900000).  These constants mirror
 * airoha-npu-firmware/include/npu_shared.h; the firmware's WFO plugin
 * static-asserts that the two headers agree.
 */
#ifndef WFO_LAYOUT_H
#define WFO_LAYOUT_H

#define WFO_SHMEM_BASE          0x1E900000u
#define WFO_SHMEM_SIZE          0x00010000u
#define WFO_SHMEM_SITES_OFF     0x00002280u
#define WFO_SHMEM_TX_RING_OFF   0x00002E80u
#define WFO_SHMEM_RX_RING_OFF   0x00003680u
#define WFO_SHMEM_CTRL_OFF      0x00003E80u

#define WFO_MAX_SITES           32u
#define WFO_TX_RING_SIZE        64u
#define WFO_RX_RING_SIZE        64u

#endif /* WFO_LAYOUT_H */
