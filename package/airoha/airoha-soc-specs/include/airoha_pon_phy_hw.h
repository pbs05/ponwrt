/* SPDX-License-Identifier: GPL-2.0-only */
/* Shared Airoha PON hardware register definitions. */
#ifndef AIROHA_PON_PHY_HW_H
#define AIROHA_PON_PHY_HW_H

#ifndef __KERNEL__
#ifndef BIT
#define BIT(x) (1U << (x))
#endif
#endif

/* -------------------------------------------------------------------------
 * Digital (GEPON CSR) block, base 0x1faf0000 -- en7581_reg.h:76-200
 * ------------------------------------------------------------------------- */
#define AIROHA_PON_PHY_GEPON_PHYSET3		0x0108U	/* line 79: PLL reset bit31 */
#define AIROHA_PON_PHY_GEPON_PHYSET3_PLL_RST	BIT(31)
#define AIROHA_PON_PHY_GEPON_PHYSET10		0x0124U	/* line 81: GPON mode select bit31 */
#define AIROHA_PON_PHY_GEPON_GPON_MODE		BIT(31)
#define AIROHA_PON_PHY_GEPON_PHYSTA1		0x0130U	/* line 82 */
#define AIROHA_PON_PHY_GEPON_PHYSTA1_RDY_MASK	(0x7U << 18)
#define AIROHA_PON_PHY_GEPON_PHYSTA1_RDY_VAL	(0x6U << 18)
#define AIROHA_PON_PHY_GEPON_XPON_SETTING	0x0138U	/* line 83 */
#define AIROHA_PON_PHY_GEPON_XPON_SETTING_DFLT	0x0000014fU
#define AIROHA_PON_PHY_GEPON_PHYRX_STATUS	0x021CU	/* line 91: sync status [3:0] == 0xa */
#define AIROHA_PON_PHY_GEPON_PHYRX_SYNC_MASK	0x0fU	/* line 213 */
#define AIROHA_PON_PHY_GEPON_PHYRX_SYNC_OK	0x0aU	/* line 214 */
#define AIROHA_PON_PHY_XEPON_DUMMY_RX		0x0290U
#define AIROHA_PON_PHY_XEPON_CONT_TX		BIT(21)
#define AIROHA_PON_PHY_GEPON_RT_DELAY_CTRL	0x02CCU	/* line 124 */
#define AIROHA_PON_PHY_GEPON_RT_DELAY_VALUE	0x02D4U	/* line 126 */
#define AIROHA_PON_PHY_GEPON_RT_DELAY_STATIC	0x02D8U	/* line 127 */
#define AIROHA_PON_PHY_GEPON_PSYNC_DET_PHASE	0x02DCU	/* line 128 */
#define AIROHA_PON_PHY_GEPON_PSYNC_UPDATE	0x0300U	/* line 137 */
#define AIROHA_PON_PHY_GEPON_PSYNC_FORCE	0x0304U	/* line 138 */
#define AIROHA_PON_PHY_GEPON_PSYNC_DET_CNT	0x0318U	/* line 143 */
#define AIROHA_PON_PHY_GEPON_GPON_PREAMBLE	0x0400U	/* line 146 */
#define AIROHA_PON_PHY_GEPON_GPON_DELIMITER	0x0404U	/* line 147 */
#define AIROHA_PON_PHY_GEPON_GPON_EXT_PREAMBLE	0x0408U	/* line 148 */
#define AIROHA_PON_PHY_GEPON_TX_BURST_CNT	0x0438U	/* line 157 */
#define AIROHA_PON_PHY_GEPON_XPON_STA		0x05E0U	/* line 195 */
#define AIROHA_PON_PHY_GEPON_XPON_STA_LOS	BIT(0)
#define AIROHA_PON_PHY_GEPON_XPON_INT_EN	0x05F0U	/* line 198 */
#define AIROHA_PON_PHY_GEPON_XPON_INT_CLR	0x05F4U	/* line 199 */
#define AIROHA_PON_PHY_GEPON_XPON_INT_STA	0x05F8U	/* line 200 */
/* Interrupt bit positions, en7581_reg.h:239-259 */
#define AIROHA_PON_PHY_GEPON_INT_TRANS_LOS	BIT(0)
#define AIROHA_PON_PHY_GEPON_INT_LOF		BIT(1)
#define AIROHA_PON_PHY_GEPON_INT_PHYRDY		BIT(5)
#define AIROHA_PON_PHY_GEPON_INT_NO_LOS		BIT(8)

/* -------------------------------------------------------------------------
 * XGPON PHY block, base+0xA04 -- en7581_reg.h:378-457
 * ------------------------------------------------------------------------- */
#define AIROHA_PON_PHY_XG_RX_SYNC_CTRL		0x0A04U	/* line 378 */
#define AIROHA_PON_PHY_XG_RX_MODE_MASK		(0x7U << 8)
#define AIROHA_PON_PHY_XG_RX_MODE_XGPON		BIT(8)
#define AIROHA_PON_PHY_XG_RX_SYNC_ENABLE	BIT(16)	/* line 475 */
#define AIROHA_PON_PHY_XG_RX_DATA_BIT_SWAP	BIT(17)	/* line 474 */
#define AIROHA_PON_PHY_XG_PHY_RST_N		0x0A0CU	/* line 380: 0 = assert, 3 = release */
#define AIROHA_PON_PHY_XG_RST_ASSERT		0x0U
#define AIROHA_PON_PHY_XG_RST_RELEASE		0x3U
#define AIROHA_PON_PHY_XG_INT_STA		0x0A10U	/* line 381 */
#define AIROHA_PON_PHY_XG_INT_EN		0x0A14U	/* line 382 */
#define AIROHA_PON_PHY_XG_INT_RX_SYNC_OK	BIT(1)	/* line 496 */
#define AIROHA_PON_PHY_XG_INT_RX_LOS		BIT(0)	/* line 497 */
#define AIROHA_PON_PHY_XG_INT_RX_LOF		BIT(2)	/* line 499 */
#define AIROHA_PON_PHY_XG_INT_RX_RDY		BIT(9)
#define AIROHA_PON_PHY_XG_INT_TX_BURST_SPACE_ERR BIT(20) /* line 485 */
#define AIROHA_PON_PHY_XG_PREAMBLE_BASE		0x0A18U
#define AIROHA_PON_PHY_XG_DELIMITER_BASE	0x0A38U
#define AIROHA_PON_PHY_XG_PROFILE_STRIDE	0x0008U
#define AIROHA_PON_PHY_XG_TX_FEC_EN_CTRL		0x0A58U	/* line 399 */
#define AIROHA_PON_PHY_XG_TX_FEC_ENABLE		0x01010101U /* line 552 */
#define AIROHA_PON_PHY_XG_PSBU_INFO_BASE	0x0A5CU
#define AIROHA_PON_PHY_XG_PSBU_STRIDE		0x0004U
#define AIROHA_PON_PHY_XG_LASER_ON_LEN		0x0A6CU	/* line 404 */
#define AIROHA_PON_PHY_XG_CONTINUE_CTRL		0x0A78U
#define AIROHA_PON_PHY_XG_CONTINUE_MASK		(BIT(0) | (0x3U << 8) | BIT(16))
#define AIROHA_PON_PHY_XG_DBG_RX_SYNC_ST		0x0B1CU	/* line 424 */
#define AIROHA_PON_PHY_XG_SYNC_STATE_MASK	0x3U
#define AIROHA_PON_PHY_XG_SYNC_STATE_IN		0x2U
#define AIROHA_PON_PHY_XG_SYNC_OK_BIT		BIT(1)	/* line 596 */
#define AIROHA_PON_PHY_XG_SFP_VLD_LEVEL		0x0B48U
#define AIROHA_PON_PHY_XG_SFP_VLD_DEFAULT	0x00000009U
#define AIROHA_PON_PHY_XG_SFP_STA		0x0B4CU	/* line 436 */
#define AIROHA_PON_PHY_XG_SFP_RX_LOS		BIT(0)	/* line 575 */
#define AIROHA_PON_PHY_XG_PHY_STA		0x0B54U	/* line 438 */
#define AIROHA_PON_PHY_XG_PHYA_READY		BIT(0)
#define AIROHA_PON_PHY_XG_TX_BURST_ADJUST	0x0BA0U	/* line 457 */

/* -------------------------------------------------------------------------
 * 10G-EPON PCS block, base+0x1000 (REG_BASE_XEPON_PCS 0x1faf1000)
 * -- en7581_reg.h:612-790
 * ------------------------------------------------------------------------- */
#define AIROHA_PON_PHY_XEPON_PCS_TX_SP0		0x1000U	/* line 614 */
#define AIROHA_PON_PHY_XEPON_PCS_TX_START_BST0	0x1008U	/* line 616 */
#define AIROHA_PON_PHY_XEPON_PCS_TX_START_BST1	0x100CU	/* line 617 */
#define AIROHA_PON_PHY_XEPON_PCS_TX_END_BST0	0x1010U	/* line 618 */
#define AIROHA_PON_PHY_XEPON_PCS_TX_END_BST1	0x1014U	/* line 619 */
#define AIROHA_PON_PHY_XEPON_PCS_TX_CTRL_CFG	0x1018U	/* line 620 */
#define AIROHA_PON_PHY_XEPON_PCS_RX_CTRL_CFG	0x101CU	/* line 621 */
#define AIROHA_PON_PHY_XEPON_PCS_INT_STATUS	0x1020U	/* line 622 */
#define AIROHA_PON_PHY_XEPON_PCS_INT_EN		0x1024U	/* line 623 */
#define AIROHA_PON_PHY_XEPON_PCS_LOGIC_RST	0x1034U	/* line 627: 0=on, 1=off */
#define AIROHA_PON_PHY_XEPON_PCS_RX_SYNC_STATUS	0x106CU	/* line 641 */
#define AIROHA_PON_PHY_XEPON_PCS_RX_SYNC_OK	BIT(31)	/* line 742 */
#define AIROHA_PON_PHY_XEPON_PCS_SFP_STATUS	0x1224U	/* line 645 (base+0x224) */
#define AIROHA_PON_PHY_XEPON_PCS_SFP_RX_LOSS	BIT(28)	/* line 730 */
#define AIROHA_PON_PHY_XEPON_PCS_TX_BST_INVLD	0x1228U	/* line 650 */
#define AIROHA_PON_PHY_XEPON_PCS_TX_LASER_HEAD	0x1234U	/* line 653 */
#define AIROHA_PON_PHY_XEPON_PCS_TX_EN_DLY_SEL	0x1280U	/* line 655 */
#define AIROHA_PON_PHY_XEPON_PCS_RX_SYNC_OK_CNT	0x12B8U	/* line 665 */
#define AIROHA_PON_PHY_XEPON_PCS_RX_SYNC_LOSS_CNT 0x12BCU /* line 666 */
/* PCS control bits, en7581_reg.h:664-678, 752-773 */
#define AIROHA_PON_PHY_XEPON_PCS_INT_SYNC_OK		BIT(31)
#define AIROHA_PON_PHY_XEPON_PCS_INT_SYNC_LOSS		BIT(30)
#define AIROHA_PON_PHY_XEPON_PCS_INT_LASER_RX_LOSS	BIT(24)
#define AIROHA_PON_PHY_XEPON_PCS_INT_LASER_TX_FAULT	BIT(23)
#define AIROHA_PON_PHY_XEPON_PCS_RX_CTRL_FEC_DEC_EN	BIT(31)
#define AIROHA_PON_PHY_XEPON_PCS_RX_CTRL_DESCR_EN	BIT(23)
#define AIROHA_PON_PHY_XEPON_PCS_RX_CTRL_PCS_RX_EN	BIT(1)
#define AIROHA_PON_PHY_XEPON_PCS_RX_CTRL_SYNC_TIMES(n)	(((u32)(n) & 0x7U) << 5)
#define AIROHA_PON_PHY_XEPON_PCS_TX_CTRL_FEC_EN		BIT(9)
#define AIROHA_PON_PHY_XEPON_PCS_TX_CTRL_SCR_EN		BIT(8)


/* -------------------------------------------------------------------------
 * AN7581 PON ANA (0x1fa8a000) / PON PMA (0x1fa8b000) PLL clock outputs.
 * Required before XG(S)-PON MAC SRAM table init commands can complete.
 * ------------------------------------------------------------------------- */
#define AIROHA_PON_ANA_JCPLL_FREQ_MEAS_EN	0x004CU
#define AIROHA_PON_ANA_TXPLL_PHY_CK_EN		0x0060U
#define AIROHA_PON_ANA_TXPLL_TCL_KBAND_VREF	0x0094U
#define AIROHA_PON_PMA_LCPLL_PWCTL0		0x0000U
#define AIROHA_PON_PMA_FORCE_JCPLL_CKOUT	0x0828U
#define AIROHA_PON_PMA_FORCE_TXPLL_CKOUT	0x0854U
#define AIROHA_PON_PMA_FORCE_PLL_EN_SEL		BIT(24)
#define AIROHA_PON_PMA_FORCE_PLL_EN		BIT(16)
#define AIROHA_PON_PMA_FORCE_PLL_CKOUT_SEL	BIT(8)
#define AIROHA_PON_PMA_FORCE_PLL_CKOUT		BIT(0)
#define AIROHA_PON_PMA_SW_LCPLL_EN		BIT(24)
#define AIROHA_PON_ANA_TXPLL_CK2_EN		BIT(8)
#define AIROHA_PON_ANA_TXPLL_CK1_EN		BIT(0)
#define AIROHA_PON_ANA_FREQ_MEAS_EN		BIT(0)
#define AIROHA_PON_ANA_750M_SYS_CK_EN		BIT(16)
#define AIROHA_PON_ANA_TXPLL_IB_EXT_EN		BIT(24)
#define AIROHA_PON_ANA_TXPLL_KBAND_MEAS_EN	BIT(16)
#define AIROHA_PON_ANA_TXPLL_KBAND_VREF_SEL	BIT(8)

#endif /* AIROHA_PON_PHY_HW_H */
