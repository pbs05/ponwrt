/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Shared PPE register facts verified for AN7581 / AN7583 / AN7552.
 *
 * The shared airoha_foe_hw.h currently carries the EN7580 (foe_fdb_7580_80Byte.h)
 * TB_CFG enable bits (31/30/29, modes 22/20/14).  AN7581/7583/7552 actually
 * use foe_fdb_7581_64Byte.h / foe_fdb_7583.h (PPE_FOE_SIZE_64 = 80 bytes):
 *
 *   foe_fdb_7581_64Byte.h:142  SRAM_TB_EN   = BIT(0)   in PPE_TB_HASH_CFG
 *   foe_fdb_7581_64Byte.h:143  DRAM_TB_EN   = BIT(16)  in PPE_TB_HASH_CFG
 *   foe_fdb_7581_64Byte.h:144  SRAM_HASH1_EN= BIT(8)   in PPE_TB_HASH_CFG
 *   foe_fdb_7581_64Byte.h:146  SRAM_HASH1_MODE shift 12
 *   foe_fdb_7581_64Byte.h:148  SRAM_HASH0_MODE shift 4
 *   foe_fdb_7581_64Byte.h:150  DRAM_HASH_MODE shift 20
 *   frame_engine.h:543-555     TB_CFG SRAM/DRAM entry count fields and bit3
 *                              (80 byte entry size) on EN7581
 *   airoha_regs.h:42           mainline FE FOE timestamp register 0x0010
 *   airoha_regs.h:252-310      mainline GLO/FLOW/UNB_AGE/BND_AGE field layout
 *
 * These definitions are shared hardware facts.
 */
#ifndef AIROHA_PPE_LOCAL_H
#define AIROHA_PPE_LOCAL_H
#ifndef __KERNEL__
#ifndef BIT
#define BIT(x) (1U << (x))
#endif
#endif

/* PPE_TB_HASH_CFG fields for AN7581/AN7583/AN7552 (80-byte FOE mode) */
#define PPE_TBH_SRAM_EN			BIT(0)
#define PPE_TBH_DRAM_EN			BIT(16)
#define PPE_TBH_SRAM_HASH1_EN		BIT(8)
#define PPE_TBH_SRAM_HASH1_MODE_SHIFT	12
#define PPE_TBH_SRAM_HASH1_MODE_MASK	(0xFU << PPE_TBH_SRAM_HASH1_MODE_SHIFT)
#define PPE_TBH_SRAM_HASH0_MODE_SHIFT	4
#define PPE_TBH_SRAM_HASH0_MODE_MASK	(0xFU << PPE_TBH_SRAM_HASH0_MODE_SHIFT)
#define PPE_TBH_DRAM_HASH_MODE_SHIFT	20
#define PPE_TBH_DRAM_HASH_MODE_MASK	(0xFU << PPE_TBH_DRAM_HASH_MODE_SHIFT)

/* PPE_TB_CFG fields (frame_engine.h:543-555; bit 3 = 0 for 80B) */
#define PPE_TBC_SRAM_NUM_SHIFT		24
#define PPE_TBC_SRAM_NUM_MASK		(0x7U << 24)
#define PPE_TBC_DRAM_NUM_SHIFT		0
#define PPE_TBC_DRAM_NUM_MASK		0x7U
#define PPE_TBC_ENTRY_SIZE_BIT		BIT(3)
#define PPE_TBC_ENTRY_SIZE_80B		0U
#define PPE_TBC_SEARCH_MISS_SHIFT	4
#define PPE_TBC_SEARCH_MISS_MASK	(0x3U << 4)
#define PPE_TBC_KA_SHIFT		12

/* PPE_GLO_CFG / PPE_FLOW_CFG (mainline airoha_regs.h:252-264) */
#define PPE_GLO_EN			BIT(0)
#define PPE_FLOW_IP6_5T_ROUTE		BIT(9)
#define PPE_FLOW_IP4_NAT		BIT(12)
#define PPE_FLOW_IP4_NAPT		BIT(13)

/* Aging / rates (mainline airoha_regs.h:289-310) */
#define PPE_BNDR_L2B_SHIFT		16
#define PPE_BNDR_L2B_MASK		(0xFFFFU << 16)
#define PPE_BNDR_SHIFT			0
#define PPE_BNDR_MASK			0xFFFFU
#define PPE_UNB_AGE_MIN_SHIFT		16
#define PPE_UNB_AGE_DELTA_SHIFT		0
#define PPE_UNB_AGE_DELTA_MASK		0xFFU
#define PPE_BND_AGE0_NON_L4_SHIFT	16
#define PPE_BND_AGE0_UDP_SHIFT		0
#define PPE_BND_AGE1_TCP_FIN_SHIFT	16
#define PPE_BND_AGE1_TCP_SHIFT		0
#define PPE_HASH_SEED_VAL		0x12345678U

/* PPE SRAM indirect window (mainline airoha_regs.h:335-344) */
#define PPE_SRAM_CTRL			0x31cU
#define PPE_SRAM_ENTRY_BASE		0x320U
#define PPE_SRAM_CTRL_ACK		BIT(31)
#define PPE_SRAM_CTRL_ENTRY_SHIFT	8
#define PPE_SRAM_CTRL_ENTRY_MASK	(0xFFFFU << 8)
#define PPE_SRAM_CTRL_WR		BIT(1)
#define PPE_SRAM_CTRL_REQ		BIT(0)

/* Mainline FE FOE timestamp register */
#define PPE_FE_FOE_TS_REG		0x0010U

/* QDMA LMGR / PSE buffer usage registers (shared airoha_qdma_hw.h) */
#define PPE_QDMA_LMGR_NUM_MASK		0x1FFFFU

/* PSE IQ occupancy fields (private/fe/fe_reg_en7512.h:362-369) */
#define PPE_PSE_IQ_STA1_REG		0x0110U
#define PPE_PSE_IQ_STA2_REG		0x0114U
#define PPE_PSE_IQ_P0_SHIFT		0
#define PPE_PSE_IQ_P1_SHIFT		8
#define PPE_PSE_IQ_P2_SHIFT		16
#define PPE_PSE_IQ_P4_SHIFT		0
#define PPE_PSE_IQ_P5_SHIFT		8
#define PPE_PSE_IQ_P6_SHIFT		16
#define PPE_PSE_PORT_Q_USE_STA2_REG	0x0158U
#define PPE_PSE_P2_IQ_SHIFT		16
#define PPE_PSE_P2_IQ_MASK		0x7FFFU

/* QDMA GLB_CFG reset bits (mainline airoha_regs.h:448-466) */
#define PPE_QDMA_GLB_RESET		BIT(23)
#define PPE_QDMA_GLB_RESET_DONE		BIT(22)
#define PPE_QDMA_GLB_TX_DMA_EN		BIT(0)
#define PPE_QDMA_GLB_RX_DMA_EN		BIT(2)

#endif /* AIROHA_PPE_LOCAL_H */
