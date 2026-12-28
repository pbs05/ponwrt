/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * Clean-room host-shared WFO descriptor and per-station site protocol.
 *
 * The firmware plugin and the kmod-airoha-wfo host module share the same
 * structures in NPU shared SRAM.  All fields are 32-bit little-endian.
 * Host-owned configuration and firmware-owned state/counters are separated
 * by convention in each structure; every field has a single writer.
 */
#ifndef WFO_PROTOCOL_H
#define WFO_PROTOCOL_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif
#include "wfo_layout.h"

#define WFO_CTRL_MAGIC          0x57464F31u /* "WFO1" */
#define WFO_PROTO_VERSION       1u

/* npu_wfo_site.flags */
#define WFO_SITE_F_VALID        (1u << 0)
#define WFO_SITE_F_LIMIT_EN     (1u << 1)
#define WFO_SITE_F_TARGET_EN    (1u << 2)
#define WFO_SITE_F_DELAY_EN     (1u << 3)

/* npu_wfo_tx_desc.flags */
#define WFO_TX_F_VALID          (1u << 0)
#define WFO_TX_F_HOST           (1u << 1) /* frame came from host path */
#define WFO_TX_F_MGMT           (1u << 2) /* management/control frame */
#define WFO_TX_F_NO_DROP        (1u << 3) /* exempt from AQM/limit */
#define WFO_TX_F_LARGE          (1u << 4) /* > 2 KiB, jumbo pair */

/* npu_wfo_tx_desc.status / rx_desc.status */
#define WFO_DESC_PENDING        0u
#define WFO_DESC_ACCEPTED       1u
#define WFO_DESC_DROP_LIMIT     2u
#define WFO_DESC_DROP_AQM       3u
#define WFO_DESC_UNSUPPORTED    4u
#define WFO_DESC_INVALID        5u
#define WFO_DESC_EMITTED        6u
#define WFO_DESC_EMIT_FULL      7u

/* Descriptor forwarding hints encoded in flags[15:8]. */
#define WFO_TX_F_SRC_FPORT_SHIFT 8
#define WFO_TX_F_SRC_FPORT_MASK  (0xFu << WFO_TX_F_SRC_FPORT_SHIFT)
#define WFO_TX_F_QID_SHIFT       12
#define WFO_TX_F_QID_MASK        (0x7u << WFO_TX_F_QID_SHIFT)
#define WFO_RX_F_DST_FPORT_SHIFT 8
#define WFO_RX_F_DST_FPORT_MASK  (0xFu << WFO_RX_F_DST_FPORT_SHIFT)

/* Per-station site.  Host configures the first eight fields; the firmware
 * owns first_above_us..aqm_drops; the host/hook increments done on each
 * tx-done report.  A host write to configuration must set the site invalid,
 * update, then set valid again. */
struct npu_wfo_site {
    uint32_t valid;
    uint32_t flags;
    uint32_t limit_frames;
    uint32_t target_frames;
    uint32_t interval_us;
    uint32_t delay_us;
    uint32_t min_q;
    uint32_t small_len;
    /* firmware-owned CoDel / queue state */
    uint32_t first_above_us;
    uint32_t drop_next_us;
    uint32_t count;
    uint32_t dropping;
    uint32_t above;
    uint32_t oldest_us;
    uint32_t sent;
    uint32_t done;            /* host/hook increments */
    uint32_t limit_drops;
    uint32_t aqm_drops;
    uint32_t last_drop_us;
    uint32_t reserved[5];
};
_Static_assert(sizeof(struct npu_wfo_site) == 96, "wfo site is 96B");

/* Ring descriptor, TX (host fills, firmware consumes). */
struct npu_wfo_tx_desc {
    uint32_t cookie;
    uint32_t data_ptr;       /* NPU physical address, informational */
    uint32_t len;
    uint32_t sta_id;
    uint32_t flags;
    uint32_t seq;
    uint32_t status;         /* firmware writes WFO_DESC_* */
    uint32_t done_seq;       /* firmware writes seq when processed */
};
_Static_assert(sizeof(struct npu_wfo_tx_desc) == 32, "wfo tx desc is 32B");

/* Ring descriptor, RX (host fills with WED/RRO-derived generic entries). */
struct npu_wfo_rx_desc {
    uint32_t cookie;
    uint32_t data_ptr;
    uint32_t len;
    uint32_t sta_id;
    uint32_t flags;
    uint32_t seq;
    uint32_t status;
    uint32_t done_seq;
};
_Static_assert(sizeof(struct npu_wfo_rx_desc) == 32, "wfo rx desc is 32B");

struct npu_wfo_ctrl {
    uint32_t magic;            /* WFO_CTRL_MAGIC, firmware sets at init */
    uint32_t version;
    uint32_t wifi_profile;     /* 0 = none, 1 = MT7992 (Eagle), 2 = Kite */
    uint32_t flags;
    /* TX generic ring: host owns tail, firmware owns head. */
    uint32_t tx_head;
    uint32_t tx_tail;
    uint32_t tx_enabled;
    uint32_t tx_max_outstanding;
    /* RX generic ring. */
    uint32_t rx_head;
    uint32_t rx_tail;
    uint32_t rx_enabled;
    uint32_t rx_reserved;
    /* firmware counters */
    uint32_t tx_accepted;
    uint32_t tx_drop_limit;
    uint32_t tx_drop_aqm;
    uint32_t tx_invalid;
    uint32_t rx_processed;
    uint32_t rx_invalid;
    uint32_t tx_drop_nodrop;
    uint32_t reserved0;
    /* capability masks: bit n corresponds to wfo_ring_id bit n */
    uint32_t supported_rings;
    uint32_t unsupported_rings;
    uint32_t reserved[36];     /* pad to 128 bytes? total used below */
};
_Static_assert(sizeof(struct npu_wfo_ctrl) <= 256, "wfo ctrl fits 256B");

/* Ring identifiers used by the WFO mailbox RING_CFG command. */
enum wfo_ring_id {
    WFO_RING_GENERIC_TX = 0,
    WFO_RING_GENERIC_RX = 1,
    WFO_RING_SILICON_EAGLE_RXDMAD = 0x100,
    WFO_RING_SILICON_EAGLE_RX0 = 0x101,
    WFO_RING_SILICON_EAGLE_RX1 = 0x102,
    WFO_RING_SILICON_EAGLE_TX0 = 0x103,
    WFO_RING_SILICON_EAGLE_TX1 = 0x104,
    WFO_RING_SILICON_EAGLE_TX_DONE = 0x105,
    WFO_RING_SILICON_EAGLE_MSDU_PAGE = 0x106,
    WFO_RING_SILICON_KITE_RX = 0x200,
    WFO_RING_SILICON_KITE_BA = 0x201,
    WFO_RING_SILICON_KITE_REORDER = 0x202,
    WFO_RING_SILICON_KITE_TDMA = 0x203,
    WFO_RING_SILICON_INODE = 0x204,
};

/* Firmware capability bits returned by GET_CAPS / stored in ctrl. */
#define WFO_CAP_GENERIC_TX          (1u << 0)
#define WFO_CAP_GENERIC_RX          (1u << 1)
#define WFO_CAP_SITE_QLIMIT         (1u << 2)
#define WFO_CAP_SITE_CODEL          (1u << 3)
#define WFO_CAP_SILICON_RRO         (1u << 31) /* never set: unverified */

/* Mailbox commands on MFUNC_WIFI (payload starts with struct wfo_cmd). */
enum wfo_cmd_id {
    WFO_CMD_GET_CAPS = 0,
    WFO_CMD_RING_CFG = 1,
    WFO_CMD_SITE_SET = 2,
    WFO_CMD_SITE_GET = 3,
    WFO_CMD_SITE_RESET = 4,
    WFO_CMD_GET_STATS = 5,
};

enum wfo_ring_action {
    WFO_RING_ACTION_DISABLE = 0,
    WFO_RING_ACTION_ENABLE = 1,
};

/* Request layout inside airoha_npu_mbox_slot.payload (240 bytes available). */
struct wfo_cmd {
    uint32_t cmd;
    uint32_t ring_id;         /* RING_CFG */
    uint32_t action;          /* RING_CFG */
    uint32_t site_id;         /* SITE_* */
    uint32_t arg[4];
};
struct wfo_cmd_rsp {
    uint32_t cmd;
    uint32_t status;          /* WFO status code, 0 = ok */
    uint32_t detail;
    uint32_t value;
    uint32_t data[8];
};

#define WFO_ERR_OK               0u
#define WFO_ERR_EINVAL           1u
#define WFO_ERR_UNSUPPORTED_RING 2u
#define WFO_ERR_BAD_SITE         3u
#define WFO_ERR_DISABLED         4u
#define WFO_ERR_BUSY             5u

/* SITE_SET/SITE_GET payload structures. */
struct wfo_site_cfg {
    uint32_t valid;
    uint32_t flags;
    uint32_t limit_frames;
    uint32_t target_frames;
    uint32_t interval_us;
    uint32_t delay_us;
    uint32_t min_q;
    uint32_t small_len;
};
struct wfo_site_op {
    uint32_t site_id;
    struct wfo_site_cfg cfg;
};
struct wfo_site_rsp {
    struct wfo_cmd_rsp rsp;
    struct npu_wfo_site site;
};
_Static_assert(sizeof(struct wfo_cmd_rsp) == 48, "wfo rsp is 48B");
_Static_assert(sizeof(struct wfo_site_rsp) <= 240, "site rsp fits payload");

/* Ring configuration is fixed at the shared SRAM offsets above; host only
 * enables/disables it.  No host-supplied base address is accepted because a
 * foreign DMA ring would not be reachable by the firmware without the
 * verified silicon ring programming sequence. */

#endif /* WFO_PROTOCOL_H */
