/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Clean-room inter-module dataplane contract between kmod-airoha-xpon
 * and kmod-airoha-ppe-ext (no private vendor hook, RCU-safe, eliminates ponmac-error).
 */
#ifndef AIROHA_XPON_CONTRACT_H
#define AIROHA_XPON_CONTRACT_H

#include <stdint.h>
#include <stdbool.h>

enum airoha_pon_mode {
    AIROHA_PON_OFF         = 0,
    AIROHA_PON_GPON        = 1,
    AIROHA_PON_XGPON       = 2, /* 10G/2.5G Asymmetric ITU-T G.987 */
    AIROHA_PON_XGSPON      = 3, /* 10G/10G Symmetric ITU-T G.9807 */
    AIROHA_PON_EPON_1G     = 4,
    AIROHA_PON_10GEPON_ASY = 5, /* 10G/1G IEEE 802.3av */
    AIROHA_PON_10GEPON_SYM = 6, /* 10G/10G IEEE 802.3av */
};

struct airoha_pon_egress_target {
    uint16_t gem_or_llid;   /* Written into FOE.etype (bits[11:0]) & QDMA1 TX msg0 */
    uint8_t  tcont_channel; /* Written into FOE.qmap.channel (0..31) */
    uint8_t  default_qid;   /* Written into FOE.qmap.qid (0..7) */
    uint16_t ani_vid;       /* Outer PON VLAN ID */
    uint16_t ani_tpid;      /* 0x8100 or 0x88a8 */
    uint8_t  pbit_override; /* 0..7, or 0xFF to preserve */
    bool     valid;
};

/* GPON/XGS-PON & EPON MBI/MPI Stop Registers for 7-Step Safe T-CONT Drain */
#define AIROHA_GPON_MBI_MPI_STOP_OFS    0x0160U /* Bit 0: RX stop, Bit 8: TX stop */
#define AIROHA_EPON_GLB_CFG_OFS         0x0000U /* Bit 8: TX stop, Bit 9: RX stop */
#define AIROHA_EPON_GLB_STS1_OFS        0x0008U /* EN7581: txmbi_stop_sts bit26, txmpi_stop_sts bit28 */

struct net_device;

struct airoha_xpon_dp_ops {
    uint32_t abi_version;
    struct net_device *xpon_netdev;
    enum airoha_pon_mode (*get_active_mode)(void);
    int (*resolve_egress)(const struct net_device *wan_dev, uint16_t uni_vid,
                          uint8_t dscp, struct airoha_pon_egress_target *out);
    int (*purge_ppe_by_tcont)(uint8_t tcont_channel);
};

#define AIROHA_XPON_DP_ABI_V1           0x20261217U

#endif /* AIROHA_XPON_CONTRACT_H */
