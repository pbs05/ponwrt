/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * Clean-room Ingress Frame Classifier (IFC 64-TCAM + Dual-LUT + 64b MIB)
 * and 16-byte FE RX Metadata Descriptor for Airoha AN7581 / AN7583 / AN7552.
 */
#ifndef AIROHA_IFC_HW_H
#define AIROHA_IFC_HW_H

#include <stdint.h>

/* Offsets from AIROHA_FE_BASE (0x1fb50000) */
#define AIROHA_FE_IFC_CFG_REG           0x0200U
#define AIROHA_FE_IFC_CTRL_REG          0x0204U
#define AIROHA_FE_IFC_DATA0_REG         0x0210U
#define AIROHA_FE_IFC_DATA1_REG         0x0214U
#define AIROHA_FE_IFC_DATA2_REG         0x0218U
#define AIROHA_FE_IFC_DATA3_REG         0x021cU
#define AIROHA_FE_IFC_CNT_ID_REG(idx)   (0x0240U + (((uint32_t)(idx) / 8U) << 2))

/*
 * The 16 UDF extractors share 8 registers (0x0220..0x023c), two 16-bit
 * selectors per register (do not overlap CNT_ID at 0x0240..0x025c):
 *   bits [1:0]   / [17:16] = extraction base (0=L2, 1=L3, 2=L4, 3=reserved)
 *   bits [15:2]  / [31:18] = 14-bit byte offset (mask 0x3FFF)
 */
#define AIROHA_FE_IFC_UDF_PAIR_REG(i)   (0x0220U + (((uint32_t)(i) >> 1) << 2))
#define AIROHA_FE_IFC_UDF_BASE_SHIFT(i) ((((uint32_t)(i)) & 1U) << 4)
#define AIROHA_FE_IFC_UDF_OFFSET_SHIFT(i) (2U + ((((uint32_t)(i)) & 1U) << 4))
#define AIROHA_FE_IFC_UDF_BASE_MASK(i)  (0x3U << AIROHA_FE_IFC_UDF_BASE_SHIFT(i))
#define AIROHA_FE_IFC_UDF_OFFSET_MASK(i) (0x3FFFU << AIROHA_FE_IFC_UDF_OFFSET_SHIFT(i))

/* Fast VIP Bypass Table (i = 0..31) */
#define AIROHA_FE_VIP_EN_REG(i)         (0x0300U + ((uint32_t)(i) << 3))
#define AIROHA_FE_VIP_PATN_REG(i)       (0x0304U + ((uint32_t)(i) << 3))

/* FE_IFC_CFG bits */
#define AIROHA_IFC_CFG_GLOBAL_EN        (1U << 0)
#define AIROHA_IFC_CFG_P0_EN            (1U << 1)
#define AIROHA_IFC_CFG_DPI_EN           (1U << 13)
#define AIROHA_IFC_CFG_OTHERS_EN        (1U << 23)

/* FE_IFC_CTRL indirect command encoding */
#define AIROHA_IFC_CTRL_REQ             (1U << 0)
#define AIROHA_IFC_CTRL_CMD_SHIFT       1U
#define AIROHA_IFC_CTRL_SEL_SHIFT       4U
#define AIROHA_IFC_CTRL_OFST_SHIFT      8U
#define AIROHA_IFC_CTRL_ID_SHIFT        16U
#define AIROHA_IFC_CTRL_ACK             (1U << 31)

#define AIROHA_IFC_TCAM_NUM_RULES       64U
#define AIROHA_IFC_LUT0_NUM_ENTRIES     16U
#define AIROHA_IFC_LUT1_NUM_ENTRIES     112U /* 7 subtables * 16 entries */
#define AIROHA_IFC_RULE_WORDS           9U
#define AIROHA_IFC_ACTION_WORDS         6U

enum airoha_ifc_table_sel {
    AIROHA_IFC_SEL_TCAM = 0,
    AIROHA_IFC_SEL_LUT1 = 1,
    AIROHA_IFC_SEL_ACT  = 2,
    AIROHA_IFC_SEL_MIB  = 3,
};

enum airoha_ifc_cmd {
    AIROHA_IFC_CMD_READ  = 0,
    AIROHA_IFC_CMD_WRITE = 1,
    AIROHA_IFC_CMD_CLEAR = 2,
};

enum airoha_ifc_match_field {
    AIROHA_IFC_F_DMAC             = 1,
    AIROHA_IFC_F_SMAC             = 2,
    AIROHA_IFC_F_DIPV4            = 3,
    AIROHA_IFC_F_SIPV4            = 4,
    AIROHA_IFC_F_DIPV6_0          = 5,
    AIROHA_IFC_F_DIPV6_1          = 6,
    AIROHA_IFC_F_DIPV6_2          = 7,
    AIROHA_IFC_F_DIPV6_3          = 8,
    AIROHA_IFC_F_SIPV6_0          = 9,
    AIROHA_IFC_F_SIPV6_1          = 10,
    AIROHA_IFC_F_SIPV6_2          = 11,
    AIROHA_IFC_F_SIPV6_3          = 12,
    AIROHA_IFC_F_FLOW_LABEL       = 13,
    AIROHA_IFC_F_SINF             = 14,
    AIROHA_IFC_F_FRAME_TYPE       = 15,
    AIROHA_IFC_F_VPM0             = 16,
    AIROHA_IFC_F_VPM1             = 17,
    AIROHA_IFC_F_VID0             = 18,
    AIROHA_IFC_F_PBIT0            = 19,
    AIROHA_IFC_F_VID1             = 20,
    AIROHA_IFC_F_PBIT1            = 21,
    AIROHA_IFC_F_ETYPE            = 22,
    AIROHA_IFC_F_GEMPORT          = 23,
    AIROHA_IFC_F_IPV4_PROTO       = 24,
    AIROHA_IFC_F_IPV6_NXTHDR      = 25,
    AIROHA_IFC_F_IPV4_DSCP        = 26,
    AIROHA_IFC_F_IPV6_TC          = 27,
    AIROHA_IFC_F_DPORT            = 28,
    AIROHA_IFC_F_SPORT            = 29,
    AIROHA_IFC_F_PPPOE_SESSION    = 30,
    AIROHA_IFC_F_DMAC_TYPE        = 31,
    AIROHA_IFC_F_UDF0             = 32,
    AIROHA_IFC_F_UDF15            = 47,
    AIROHA_IFC_F_TCP_FLAGS        = 48,
};

/* 16-Byte Little-Endian FE->QDMA RX Metadata Header (AN7581 / AN7583) */
struct airoha_fe_rx_msg {
    union {
        struct {
            /* Word 0 */
            uint32_t hopflag   : 3;
            uint32_t channel   : 5;
            uint32_t oam       : 1;
            uint32_t ptp       : 1;
            uint32_t resv0     : 1;
            uint32_t crc_err   : 1;
            uint32_t runt_err  : 1;
            uint32_t long_err  : 1;
            uint32_t gem_port  : 16;
            uint32_t no_mic    : 1;
            uint32_t resv1     : 1;
            /* Word 1 */
            uint32_t ppe_entry : 16;
            uint32_t crsn      : 5;
            uint32_t sport     : 5;
            uint32_t l4_frag   : 1;
            uint32_t l4_valid  : 1;
            uint32_t ip4_frag  : 1;
            uint32_t is_ipv4   : 1;
            uint32_t is_ipv6   : 1;
            uint32_t dei       : 1;
            /* Word 2 */
            uint32_t l2_len    : 7;
            uint32_t ifc_hit   : 1;
            uint32_t ifc_fid   : 8;
            uint32_t resv2     : 16;
            /* Word 3 */
            uint32_t resv3;
        };
        uint32_t words[4];
    };
};

_Static_assert(sizeof(struct airoha_fe_rx_msg) == 16, "FE RX Msg must be 16B");

#endif /* AIROHA_IFC_HW_H */
