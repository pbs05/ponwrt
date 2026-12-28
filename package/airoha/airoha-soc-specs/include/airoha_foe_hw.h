/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * Clean-room 80-byte Little-Endian PPE Flow Offload Engine (FOE) hardware layout
 * for Airoha AN7581 / AN7583 / AN7552 (L2 Bridge, IPv4 HNAPT, DS-Lite, IPv6 5T).
 */
#ifndef AIROHA_FOE_HW_H
#define AIROHA_FOE_HW_H

#include <stdint.h>
#include <stddef.h>

/* PPE Register Offsets relative to PPE1 (0x1fb50c00) or PPE2 (0x1fb51c00) */
#define AIROHA_PPE_FQFC_CFG             0x000U
#define AIROHA_PPE_IQ_CFG               0x004U
#define AIROHA_PPE_QUE_STA              0x008U
#define AIROHA_PPE_GLO_CFG              0x200U
#define AIROHA_PPE_FLOW_CFG             0x204U
#define AIROHA_PPE_IP_PROT_CHK          0x208U
#define AIROHA_PPE_TB_CFG               0x21cU
#define AIROHA_PPE_TB_BASE              0x220U
#define AIROHA_PPE_TB_USED              0x224U
#define AIROHA_PPE_BNDR                 0x228U
#define AIROHA_PPE_BIND_LMT_0           0x22cU
#define AIROHA_PPE_BIND_LMT_1           0x230U
#define AIROHA_PPE_KA                   0x234U
#define AIROHA_PPE_UNB_AGE              0x238U
#define AIROHA_PPE_BND_AGE_0            0x23cU
#define AIROHA_PPE_BND_AGE_1            0x240U
#define AIROHA_PPE_HASH_SEED            0x244U
#define AIROHA_PPE_DFT_CPORT0           0x248U
#define AIROHA_PPE_DFT_CPORT1           0x24cU
#define AIROHA_PPE_TB_HASH_CFG          0x250U
#define AIROHA_PPE_MCAST_PPSE           0x284U
#define AIROHA_PPE_L2B_CFG              0x288U
#define AIROHA_PPE_L2B_ETYPE_EN         0x28cU
#define AIROHA_PPE_MTU_DROP             0x300U
/* Packed 14-bit egress MTU table: two ports per 32-bit word starting at 0x304. */
#define AIROHA_PPE_MTU_BASE             0x304U
#define AIROHA_PPE_MTU_REG(idx)         (AIROHA_PPE_MTU_BASE + (((uint32_t)(idx) / 2U) << 2))
#define AIROHA_PPE_MTU_SHIFT(idx)       (((uint32_t)(idx) & 1U) << 4)
#define AIROHA_PPE_MTU_MASK             0x3FFFU
#define AIROHA_PPE_MTU_WAN_EXTRA_HDR    16U
#define AIROHA_PPE_VLAN_TPID            0x318U
/*
 * AN758x uses 0x31c/0x320 as the SRAM indirect access window
 * (legacy CAH_CTRL aliases do not apply).
 */
#define AIROHA_PPE_CRSN_MASK            0x3f0U

/*
 * Vendor truth for AN7581/AN7583/AN7552:
 * foe_fdb_7581_64Byte.h:142-151 and foe_fdb_7583.h:144-160 put the
 * SRAM_TB_EN/DRAM_TB_EN/SRAM_HASH1_EN bits in PPE_TB_HASH_CFG (0x250).
 * The 31/30/29 layout belongs to the older EN7580 80-byte table and must
 * not be used on the AN758x family.
 */
#define AIROHA_PPE_TB_HASH_SRAM_EN          (1U << 0)
#define AIROHA_PPE_TB_HASH_DRAM_EN          (1U << 16)
#define AIROHA_PPE_TB_HASH_SRAM_HASH1_EN    (1U << 8)
#define AIROHA_PPE_TB_HASH_SRAM_HASH1_MODE_SHIFT 12U
#define AIROHA_PPE_TB_HASH_SRAM_HASH0_MODE_SHIFT 4U
#define AIROHA_PPE_TB_HASH_DRAM_MODE_SHIFT  20U

/* PPE_TB_CFG fields (frame_engine.h:543-555), common to the AN758x models. */
#define AIROHA_PPE_TB_SRAM_NUM_SHIFT    24U
#define AIROHA_PPE_TB_DRAM_NUM_SHIFT    0U
/* Bit 3 selects FOE entry size in PPE_TB_CFG: 0 = 80B, 1 = non-80B */
#define AIROHA_PPE_TB_ENTRY_SIZE_BIT    (1U << 3)
#define AIROHA_PPE_TB_ENTRY_SIZE_80B    0U
#define AIROHA_PPE_TB_SEARCH_MISS_SHIFT 4U
#define AIROHA_PPE_TB_KA_SHIFT          12U

/* PPE_GLO_CFG / PPE_FLOW_CFG (mainline airoha_regs.h:250-264). */
#define AIROHA_PPE_GLO_EN               (1U << 0)
#define AIROHA_PPE_FLOW_IP6_5T_ROUTE    (1U << 9)
#define AIROHA_PPE_FLOW_IP4_NAT         (1U << 12)
#define AIROHA_PPE_FLOW_IP4_NAPT        (1U << 13)

/* PPE_L2B_CFG (frame_engine.h:266-283). */
#define AIROHA_PPE_L2B_DMAC_EN          (1U << 0)
#define AIROHA_PPE_L2B_SMAC_EN          (1U << 1)
#define AIROHA_PPE_L2B_VID_EN           (1U << 2)
#define AIROHA_PPE_L2B_DSCP_EN          (1U << 6)
#define AIROHA_PPE_L2B_ETYPE_BLIST      (1U << 16)
#define AIROHA_PPE_L2B_MC_EN            (1U << 17)
#define AIROHA_PPE_L2B_BC_EN            (1U << 19)

/*
 * AN7581/AN7583/AN7552 do not implement legacy PPE CAH_CTRL cache clear;
 * use the SRAM indirect window (0x31c/0x320) and coherent DMA sync.
 * TB_CFG.DRAM_NUM encodes log2(entries / 1K), so standalone drivers must
 * allocate a power-of-two DRAM table (e.g. 32768U -> 32K, enc=5).
 */
#define AIROHA_PPE_SRAM_ENTRIES_8K      8192U
#define AIROHA_PPE_DRAM_ENTRIES_32K     32768U
#define AIROHA_PPE_TOTAL_ENTRIES_MAX    65024U

enum airoha_foe_state {
    AIROHA_FOE_INVALID = 0,
    AIROHA_FOE_UNBIND  = 1,
    AIROHA_FOE_BIND    = 2,
    AIROHA_FOE_FIN     = 3,
};

enum airoha_foe_pkt_type {
    AIROHA_PKT_IPV4_HNAPT    = 0,
    AIROHA_PKT_IPV4_HNAT     = 1,
    AIROHA_PKT_L2_BRIDGE     = 2,
    AIROHA_PKT_IPV4_DSLITE   = 3,
    AIROHA_PKT_IPV6_3T_ROUTE = 4,
    AIROHA_PKT_IPV6_5T_ROUTE = 5,
    AIROHA_PKT_IPV6_MC_ROUTE = 6,
    AIROHA_PKT_IPV6_6RD      = 7,
};

struct airoha_foe_udib1 {
    uint32_t time_stamp : 8;
    uint32_t pcnt       : 16;
    uint32_t preb       : 1;
    uint32_t pkt_type   : 3;
    uint32_t state      : 2;
    uint32_t udp        : 1;
    uint32_t sta        : 1;
};

struct airoha_foe_bfib1 {
    uint32_t time_stamp : 15;
    uint32_t ka         : 1;
    uint32_t vlan_layer : 4;
    uint32_t vpm        : 2;
    uint32_t psn        : 1;
    uint32_t rmt        : 1;
    uint32_t ttl        : 1;
    uint32_t pkt_type   : 3;
    uint32_t state      : 2;
    uint32_t udp        : 1;
    uint32_t sta        : 1;
};

/*
 * AN7581 silicon quirk (patch 986-01): LAN egress (GDMA1) MUST NEVER set
 * iblk2.fast (BIT(10)); doing so causes burst stalls and TCP freezes.
 */
#define AIROHA_FOE_IB2_FAST_PATH        (1U << 10)
#define AIROHA_FOE_IB2_FQOS             (1U << 9)
#define AIROHA_FOE_IB2_ACNT_G0_SHIFT    13U
#define AIROHA_FOE_IB2_ACNT_G0_MASK     (0x3fU << 13)
#define AIROHA_FOE_IB2_ACNT_G1_SHIFT    19U
#define AIROHA_FOE_IB2_ACNT_G1_MASK     (0x1fU << 19)
#define AIROHA_FOE_PORT_AG_DISABLED     0x7ffU
#define AIROHA_FOE_ACNT_G0_DISABLED     0x3fU
#define AIROHA_FOE_ACNT_G1_DISABLED     0x1fU
#define AIROHA_FOE_ACNT_G2_DISABLED     0x7fU
#define AIROHA_FOE_QMAP_METER_G0_DISABLED 0x7fU
#define AIROHA_FOE_METER_BYPASS         0x1ffU
#define AIROHA_FOE_METER_ALL_DISABLED   0xffffU

struct airoha_foe_iblk2 {
    uint32_t nbq     : 5;
    uint32_t fpidx   : 4;
    uint32_t fqos    : 1;
    uint32_t fast    : 1;
    uint32_t mcast   : 1;
    uint32_t pcp     : 1;
    uint32_t port_ag : 11;
    uint32_t dscp    : 8;
};

struct airoha_foe_qmap {
    uint32_t tunnel_id : 6;
    uint32_t tunnel    : 1;
    uint32_t dpi       : 1;
    uint32_t qid       : 3;
    uint32_t channel   : 5; /* PON: T-CONT slot 0..31; LAN: Switch port 1..4 or SerDes 10..12 */
    uint32_t ts_id     : 8;
    uint32_t act_dp    : 8;
};

struct airoha_foe_meter_mtu {
    uint32_t meter_grp2 : 5;
    uint32_t meter_grp3 : 4;
    uint32_t acnt_grp3  : 7;
    uint32_t tunnel_mtu : 16;
};

/* 80B L2_BRIDGE FOE Entry (iblk2 at 0x2C, vlan1/etype at 0x30) */
struct airoha_foe_l2_bridge {
    union {
        struct airoha_foe_udib1 udib1;
        struct airoha_foe_bfib1 bfib1;
        uint32_t info_blk1;
    };
    uint8_t  in_dmac_hi[4];
    uint16_t in_vlan;
    uint8_t  in_dmac_lo[2];
    uint32_t info_hsk_l2;
    uint8_t  in_smac_hi[4];
    uint16_t in_sptag;
    uint8_t  in_smac_lo[2];
    uint32_t resv1;
    uint32_t resv2;
    uint32_t hop_bitmap;
    uint32_t resv4;
    struct airoha_foe_qmap qmap;
    union {
        struct airoha_foe_iblk2 iblk2;
        uint32_t info_blk2;
    };
    uint16_t vlan1;
    uint16_t etype; /* PON: 12-bit GEM-ID / 4-bit LLID; LAN: MT7530 sptag */
    uint32_t resv5;
    uint16_t vlan2;
    uint16_t resv6;
    uint32_t resv7;
    struct airoha_foe_meter_mtu mtr;
    uint32_t resv9;
    uint32_t resv10;
    uint32_t resv11;
};

/* 80B IPv4 HNAPT / HNAT FOE Entry (iblk2 at 0x10, vlan1/etype at 0x2C) */
struct airoha_foe_ipv4_hnapt {
    union {
        struct airoha_foe_udib1 udib1;
        struct airoha_foe_bfib1 bfib1;
        uint32_t info_blk1;
    };
    uint32_t sip;
    uint32_t dip;
    uint16_t dport;
    uint16_t sport;
    union {
        struct airoha_foe_iblk2 iblk2;
        uint32_t info_blk2;
    };
    uint32_t new_sip;
    uint32_t new_dip;
    uint16_t new_dport;
    uint16_t new_sport;
    uint32_t hop_bitmap;
    uint32_t resv2;
    struct airoha_foe_qmap qmap;
    uint16_t vlan1;
    uint16_t etype; /* PON: 12-bit GEM-ID / 4-bit LLID; LAN: MT7530 sptag */
    uint8_t  dmac_hi[4];
    uint16_t vlan2;
    uint8_t  dmac_lo[2];
    uint8_t  smac_hi[4];
    uint16_t pppoe_id;
    uint8_t  smac_lo[2];
    struct airoha_foe_meter_mtu mtr;
    uint32_t resv5;
    uint32_t resv6;
    uint32_t resv7;
};

/* 80B IPv6 5-Tuple Routing FOE Entry (iblk2 at 0x2C, vlan1/etype at 0x30) */
struct airoha_foe_ipv6_5t {
    union {
        struct airoha_foe_udib1 udib1;
        struct airoha_foe_bfib1 bfib1;
        uint32_t info_blk1;
    };
    uint32_t ipv6_sip[4];
    uint32_t ipv6_dip[4];
    uint16_t dport;
    uint16_t sport;
    struct airoha_foe_qmap qmap;
    union {
        struct airoha_foe_iblk2 iblk2;
        uint32_t info_blk2;
    };
    uint16_t vlan1;
    uint16_t etype; /* PON: 12-bit GEM-ID / 4-bit LLID; LAN: MT7530 sptag */
    uint8_t  dmac_hi[4];
    uint16_t vlan2;
    uint8_t  dmac_lo[2];
    uint16_t pppoe_id;
    uint16_t smac_idx_word; /* bits[4:0] = FE MAC table index */
    struct airoha_foe_meter_mtu mtr;
    uint32_t resv9;
    uint32_t resv10;
    uint32_t resv11;
};

struct airoha_foe_entry {
    union {
        struct airoha_foe_udib1      udib1;
        struct airoha_foe_bfib1      bfib1;
        struct airoha_foe_l2_bridge  l2_bridge;
        struct airoha_foe_ipv4_hnapt ipv4_hnapt;
        struct airoha_foe_ipv6_5t    ipv6_5t;
        uint32_t                     words[20];
    };
};

_Static_assert(sizeof(struct airoha_foe_l2_bridge)  == 80, "L2_BRIDGE FOE size != 80");
_Static_assert(sizeof(struct airoha_foe_ipv4_hnapt) == 80, "IPV4_HNAPT FOE size != 80");
_Static_assert(sizeof(struct airoha_foe_ipv6_5t)    == 80, "IPV6_5T FOE size != 80");
_Static_assert(sizeof(struct airoha_foe_entry)      == 80, "Unified FOE size != 80");

_Static_assert(offsetof(struct airoha_foe_ipv4_hnapt, info_blk2) == 0x10, "v4 iblk2 != 0x10");
_Static_assert(offsetof(struct airoha_foe_ipv4_hnapt, qmap)      == 0x28, "v4 qmap != 0x28");
_Static_assert(offsetof(struct airoha_foe_ipv4_hnapt, etype)     == 0x2e, "v4 etype != 0x2e");
_Static_assert(offsetof(struct airoha_foe_ipv4_hnapt, mtr)       == 0x40, "v4 mtr != 0x40");

_Static_assert(offsetof(struct airoha_foe_l2_bridge, qmap)       == 0x28, "l2 qmap != 0x28");
_Static_assert(offsetof(struct airoha_foe_l2_bridge, info_blk2)  == 0x2c, "l2 iblk2 != 0x2c");
_Static_assert(offsetof(struct airoha_foe_l2_bridge, etype)      == 0x32, "l2 etype != 0x32");
_Static_assert(offsetof(struct airoha_foe_l2_bridge, mtr)        == 0x40, "l2 mtr != 0x40");

_Static_assert(offsetof(struct airoha_foe_ipv6_5t, qmap)         == 0x28, "v6 qmap != 0x28");
_Static_assert(offsetof(struct airoha_foe_ipv6_5t, info_blk2)    == 0x2c, "v6 iblk2 != 0x2c");
_Static_assert(offsetof(struct airoha_foe_ipv6_5t, etype)        == 0x32, "v6 etype != 0x32");
_Static_assert(offsetof(struct airoha_foe_ipv6_5t, mtr)          == 0x40, "v6 mtr != 0x40");

#endif /* AIROHA_FOE_HW_H */
