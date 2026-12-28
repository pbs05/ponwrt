/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * Additional clean-room MMIO facts used by the Open SoC drivers.
 *
 * Every offset below was cross-checked against the read-only vendor headers
 * named in the comment.  This file contains constants and inline predicates
 * only; it is not derived from vendor C implementation code.
 */
#ifndef AIROHA_HW_EXTRA_H
#define AIROHA_HW_EXTRA_H

#include <stdint.h>
#include "airoha_soc_map.h"

/* --------------------------------------------------------------------------
 * Frame Engine / PSE (vendor: private/fe/fe_reg_en7512.h)
 * -------------------------------------------------------------------------- */
#define AIROHA_PSE_BASE                     0x1fb50100UL
#define AIROHA_FE_RST_GLO_REG               0x0004U
#define AIROHA_FE_RST_GLO_FE_RST            (1U << 0)
/* PSE flow-control config: clear BIT(23) to unblock Port 7 / CDM4 / NPU pool. */
#define AIROHA_FE_PSE_FC_CFG_REG            0x0098U
#define AIROHA_FE_PSE_FC_P7_POOL_DIS        (1U << 23)
#define AIROHA_PSE_OQ_PCNT_REG              0x0110U /* spec 2.3 full-port occupancy, first word */
#define AIROHA_PSE_OQ_PCNT_REC_REG          0x0114U /* spec 2.3 full-port occupancy, recovery word */
#define AIROHA_PSE_PORT_Q_USE_STA2_REG      0x0158U /* Bits[30:16] = P2_IQ_PCNT */
#define AIROHA_PSE_P2_IQ_PCNT_SHIFT         16U
#define AIROHA_PSE_P2_IQ_PCNT_MASK          0x7FFFU
#define AIROHA_PSE_IQ_DEADLOCK_THRESHOLD    0x80U
#define AIROHA_PSE_TOTAL_IQ_THRESHOLD       0xA0U

#define AIROHA_FE_GDMA1_BASE                0x0500UL
#define AIROHA_FE_GDMA2_BASE                0x1500UL
#define AIROHA_FE_GDMA1_FWD_CFG_REG         0x0500U
#define AIROHA_FE_GDMA2_FWD_CFG_REG         0x1500U
#define AIROHA_FE_GDMA_FWD_CFG_DEFAULT      0x4444U
#define AIROHA_FE_GDMA1_TXCHN_EN_REG        0x0524U
#define AIROHA_FE_GDMA2_TXCHN_EN_REG        0x1524U
#define AIROHA_FE_GDMA1_RXCHN_EN_REG        0x0528U
#define AIROHA_FE_GDMA2_RXCHN_EN_REG        0x1528U
#define AIROHA_FE_GDMA2_COUNT_BASE          0x1600UL
#define AIROHA_FE_GDMA2_TX_OK_PKT_L_REG     0x1604U /* GDM2 + 0x104 */
#define AIROHA_FE_GDMA2_TX_OK_BYTE_L_REG    0x160CU /* GDM2 + 0x10c */
#define AIROHA_FE_GDMA2_TX_DROP_REG         0x1618U /* GDM2 + 0x118 */
#define AIROHA_FE_GDMA2_RX_OKCNT_REG        0x1648U /* GDM2 + 0x148 */
#define AIROHA_FE_GDMA2_RX_OK_PKT_L_REG     0x1648U
#define AIROHA_FE_GDMA2_RX_OVDROPCNT_REG    0x1654U /* GDM2 + 0x154 */
#define AIROHA_FE_GDMA2_RX_ERRDROP_REG      0x1658U /* GDM2 + 0x158 */
#define AIROHA_FE_GDMA2_RX_OK_BYTE_L_REG    0x165CU /* GDM2 + 0x15c */
#define AIROHA_FE_GDMA2_RX_DROP_REG         0x1668U /* GDM2 + 0x168 */
#define AIROHA_FE_GDMA2_RX_MC_REG           0x1670U /* GDM2 + 0x170 */
#define AIROHA_FE_GDMA2_RX_CRC_ERR_REG      0x1674U /* GDM2 + 0x174 */
#define AIROHA_FE_GDMA2_TX_OK_PKT_H_REG     0x1780U /* GDM2 + 0x280 */
#define AIROHA_FE_GDMA2_TX_OK_BYTE_H_REG    0x1784U /* GDM2 + 0x284 */
#define AIROHA_FE_GDMA2_RX_OK_PKT_H_REG     0x1790U /* GDM2 + 0x290 */
#define AIROHA_FE_GDMA2_RX_OK_BYTE_H_REG    0x1794U /* GDM2 + 0x294 */
#define AIROHA_FE_GDMA2_TX_CHN_VLD_REG      0x1570U

/* --------------------------------------------------------------------------
 * System SCU WAN mux (vendor: air_xpon_xsgmii_config.h / air_eth_xsgmii_EOscan.h)
 * WAN_SEL is the low byte of SCU_WAN_CONF (0x1fb00070).
 * -------------------------------------------------------------------------- */
#define AIROHA_SCU_WAN_SEL_MASK             0xFFU
#define AIROHA_SCU_WAN_SEL_GPON             0x00U
#define AIROHA_SCU_WAN_SEL_EPON_1G          0x01U
#define AIROHA_SCU_WAN_SEL_XEPON_ASY        0x06U
#define AIROHA_SCU_WAN_SEL_XEPON_SYM        0x07U
#define AIROHA_SCU_WAN_SEL_EPON_1G_ALT      0x08U
#define AIROHA_SCU_WAN_SEL_XGPON_ASY        0x09U
#define AIROHA_SCU_WAN_SEL_XGSPON_SYM       0x0AU
#define AIROHA_SCU_WAN_SEL_XGSPON_SYM_ALT   0x0BU
#define AIROHA_SCU_WAN_SEL_XGPON_ASY_ALT    0x0CU

static inline int airoha_wan_sel_allows_gpon(uint32_t wan_conf)
{
	uint32_t sel = wan_conf & AIROHA_SCU_WAN_SEL_MASK;

	return sel == AIROHA_SCU_WAN_SEL_GPON;
}

static inline int airoha_wan_sel_allows_xgpon(uint32_t wan_conf)
{
	uint32_t sel = wan_conf & AIROHA_SCU_WAN_SEL_MASK;

	return sel == AIROHA_SCU_WAN_SEL_XGPON_ASY ||
	       sel == AIROHA_SCU_WAN_SEL_XGPON_ASY_ALT;
}

static inline int airoha_wan_sel_allows_xgspon(uint32_t wan_conf)
{
	uint32_t sel = wan_conf & AIROHA_SCU_WAN_SEL_MASK;

	return sel == AIROHA_SCU_WAN_SEL_XGSPON_SYM ||
	       sel == AIROHA_SCU_WAN_SEL_XGSPON_SYM_ALT;
}

static inline int airoha_wan_sel_allows_epon(uint32_t wan_conf)
{
	uint32_t sel = wan_conf & AIROHA_SCU_WAN_SEL_MASK;

	return sel == AIROHA_SCU_WAN_SEL_EPON_1G ||
	       sel == AIROHA_SCU_WAN_SEL_EPON_1G_ALT ||
	       sel == AIROHA_SCU_WAN_SEL_XEPON_ASY ||
	       sel == AIROHA_SCU_WAN_SEL_XEPON_SYM;
}

static inline int airoha_wan_sel_allows_pon(uint32_t wan_conf)
{
	return airoha_wan_sel_allows_gpon(wan_conf) ||
	       airoha_wan_sel_allows_xgpon(wan_conf) ||
	       airoha_wan_sel_allows_xgspon(wan_conf) ||
	       airoha_wan_sel_allows_epon(wan_conf);
}

/* --------------------------------------------------------------------------
 * 10G PON digital PHY guard (0x1faf0000, 8 KiB window)
 * Offsets 0x000..0x0fc are a documented bus-lock hole.  The caller must
 * reject them before constructing the MMIO address.
 * -------------------------------------------------------------------------- */
#define AIROHA_PON_PHY_DIG_SIZE            0x2000U
#define AIROHA_PON_PHY_DIG_HOLE_END        0x00FCU
#define AIROHA_PON_PHY_DIG_UNIT            4U

static inline int airoha_pon_phy_dig_offset_valid(uint32_t offset)
{
	if (offset < AIROHA_PON_PHY_DIG_HOLE_END + AIROHA_PON_PHY_DIG_UNIT)
		return 0;
	if (offset >= AIROHA_PON_PHY_DIG_SIZE)
		return 0;
	return (offset & (AIROHA_PON_PHY_DIG_UNIT - 1U)) == 0U;
}

/* PON / XFI analog and PMA 4 KiB page bases. */
#define AIROHA_AN7581_XFI_ANA_BASE          0x1fa7a000UL
#define AIROHA_AN7581_XFI_PMA_BASE          0x1fa7b000UL
#define AIROHA_AN7581_PON_ANA_BASE          0x1fa8a000UL
#define AIROHA_AN7581_PON_PMA_BASE          0x1fa8b000UL
#define AIROHA_AN7583_XFI_ANA_BASE          0x1fa7f000UL
#define AIROHA_AN7583_XFI_PMA_BASE          0x1fa7e000UL
#define AIROHA_AN7583_PON_ANA_BASE          0x1fa8f000UL
#define AIROHA_AN7583_PON_PMA_BASE          0x1fa8e000UL
#define AIROHA_AN7552_PON_ANA_BASE          0x1faf3000UL
#define AIROHA_AN7552_PON_PMA_BASE          0x1faf4000UL

/* --------------------------------------------------------------------------
 * PON MAC drain registers
 * MBI_TX_STOP = bit 8 on all three MAC families; done bits differ by engine.
 * On AN7581 XG(S)-PON, MBI_MPI_STOP sits at base+0x5004 (not +0x5160).
 * -------------------------------------------------------------------------- */
#define AIROHA_GPON_MAC_DRAIN_REG           (AIROHA_GPON_MAC_BASE + 0x0160UL)
#define AIROHA_XGPON_MAC_DRAIN_REG          (AIROHA_XGPON_MAC_BASE + 0x0004UL)
#define AIROHA_EPON_MAC_GLB_CFG_REG         (AIROHA_EPON_MAC_BASE + 0x0000UL)
#define AIROHA_EPON_MAC_GLB_STS1_REG        (AIROHA_EPON_MAC_BASE + 0x0008UL)
#define AIROHA_PON_MAC_MBI_TX_STOP          (1U << 8)
#define AIROHA_PON_MAC_MBI_RX_STOP          (1U << 0)
#define AIROHA_PON_MAC_MPI_TX_STOP          (1U << 24)
#define AIROHA_GPON_MAC_TX_STOP_BITS        (AIROHA_PON_MAC_MBI_TX_STOP | AIROHA_PON_MAC_MPI_TX_STOP)
#define AIROHA_GPON_MAC_TX_DONE_BITS        ((1U << 9) | (1U << 31))
#define AIROHA_EPON_MAC_GLB_STS1_MBI_STOP_DONE (1U << 26)
#define AIROHA_EPON_MAC_GLB_STS1_MPI_STOP_DONE (1U << 28)
#define AIROHA_EPON_MAC_RX_STOP             (1U << 9)
#define AIROHA_EPON_MAC_TX_STOP_BITS        ((1U << 8) | (1U << 12))
#define AIROHA_EPON_MAC_TX_DONE_BITS        (AIROHA_EPON_MAC_GLB_STS1_MBI_STOP_DONE | AIROHA_EPON_MAC_GLB_STS1_MPI_STOP_DONE)

/* The XG-PON register header describes MBI_MPI_STOP at base+0x5004. */
#define AIROHA_XGPON_MBI_MPI_STOP_V2_OFS    0x0004U
#define AIROHA_XGPON_MBI_MPI_STOP_V2_REG    (AIROHA_XGPON_MAC_BASE + AIROHA_XGPON_MBI_MPI_STOP_V2_OFS)
#define AIROHA_XGPON_MBI_TX_STOP_V2         (1U << 8)
#define AIROHA_XGPON_TX_STOP_BITS           (AIROHA_PON_MAC_MBI_TX_STOP | AIROHA_PON_MAC_MPI_TX_STOP)
#define AIROHA_XGPON_TX_DONE_BITS           ((1U << 15) | (1U << 31))

/* Verified NOWIFI idle-power controls:
 * The chip-SCU page at 0x1fa20000 holds the NPU clock gates; the NPU cluster
 * page holds the SRAM bank gates.  The 0x1ec11000 NPU SCU page is reserved
 * for future/undocumented controls and is not written here.
 */
#define AIROHA_CHIP_SCU_NPU_CLK_GATE0   0x01e4U /* bit 4 */
#define AIROHA_CHIP_SCU_NPU_CLK_GATE1   0x01ecU /* bit 20 */
#define AIROHA_CHIP_SCU_NPU_CLK_GATE2   0x0204U /* bits 15:12 */
#define AIROHA_CHIP_SCU_NPU_CLK_BIT0    (1U << 4)
#define AIROHA_CHIP_SCU_NPU_CLK_BIT1    (1U << 20)
#define AIROHA_CHIP_SCU_NPU_CLK_BITS2   (0xFU << 12)
#define AIROHA_CHIP_SCU_NPU_RGS_CLK     0x01fcU
#define AIROHA_NPU_CLUSTER_SRAM_GATE0   0x0008U /* mask 0x10f */
#define AIROHA_NPU_CLUSTER_SRAM_GATE1   0x0018U /* mask 0x03030303 */
#define AIROHA_NPU_CLUSTER_SRAM_MASK0   0x010fU
#define AIROHA_NPU_CLUSTER_SRAM_MASK1   0x03030303U

/* --------------------------------------------------------------------------
 * Misc bus addresses used by optional feature drivers.
 * -------------------------------------------------------------------------- */
#define AIROHA_FTTR_OLT_MAC_SIZE            0x04a4UL
#define AIROHA_FTTR_OLT_PHY_SIZE            0x0700UL
#define AIROHA_OAM_ETHERTYPE_8809           0x8809U
#define AIROHA_MPCP_ETHERTYPE_8808          0x8808U

#endif /* AIROHA_HW_EXTRA_H */