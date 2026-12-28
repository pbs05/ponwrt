/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * Clean-room QDMA0 (LAN 0x1fb54000) & QDMA1 (WAN 0x1fb56000) CSR offsets,
 * HW_FWD LMGR anti-starvation watermarks, and 32-byte DMA Ring Descriptor.
 *
 * Register offsets are verified against the read-only vendor headers
 * private/qdma/qdma_lan/qdma_reg_7583.h and qdma_wan/qdma_reg_7583.h.
 * No vendor implementation code is included.
 */
#ifndef AIROHA_QDMA_HW_H
#define AIROHA_QDMA_HW_H

#include <stdint.h>

/* QDMA CSR Offsets */
#define AIROHA_QDMA_INFO                0x0000U
#define AIROHA_QDMA_GLB_CFG             0x0004U
#define AIROHA_QDMA_HWFWD_DSCP_BASE     0x0010U
#define AIROHA_QDMA_HWFWD_BUFF_BASE     0x0014U
#define AIROHA_QDMA_HWFWD_DSCP_CFG      0x0018U
#define AIROHA_QDMA_INT_STATUS1         0x0020U
#define AIROHA_QDMA_INT_STATUS2         0x0024U
#define AIROHA_QDMA_IRQ2_BASE           0x0048U
#define AIROHA_QDMA_IRQ2_CFG            0x004cU
#define AIROHA_QDMA_IRQ_BASE            0x0050U
#define AIROHA_QDMA_IRQ_CFG             0x0054U
#define AIROHA_QDMA_IRQ_CLEAR_LEN       0x0058U
#define AIROHA_QDMA_IRQ_STATUS          0x005cU
#define AIROHA_QDMA_IRQ_PTIME           0x0060U
#define AIROHA_QDMA_INGRESS_TRTCM_CFG   0x0070U
#define AIROHA_QDMA_INGRESS_TRTCM_PARAM 0x0074U
#define AIROHA_QDMA_INGRESS_TRTCM_DATA_LO 0x0078U
#define AIROHA_QDMA_INGRESS_TRTCM_DATA_HI 0x007cU
#define AIROHA_QDMA_QUEUE_CLOSE_BASE    0x00a0U
#define AIROHA_QDMA_FLOWCNT_GRP_CFG     0x00f0U /* Flow counter group status */
/* Debug & SDN counters (qdma_reg_7583.h:263,285,1314-1410) */
#define AIROHA_QDMA_DBG_CNTR_CFG(i)     (0x0400U + ((uint32_t)(i) << 3))
#define AIROHA_QDMA_DBG_CNTR_VAL(i)     (0x0404U + ((uint32_t)(i) << 3))
#define AIROHA_QDMA_DBG_CNTR_MAX        64U
#define AIROHA_QDMA_DBG_CNTR_EN         (1U << 31)
#define AIROHA_QDMA_DBG_CNTR_ALL_CHNL   (1U << 30)
#define AIROHA_QDMA_DBG_CNTR_ALL_QUEUE  (1U << 29)
#define AIROHA_QDMA_DBG_CNTR_ALL_RING   (1U << 28)
#define AIROHA_QDMA_DBG_CNTR_SRC_SHIFT  24U
#define AIROHA_QDMA_DBG_CNTR_RING_SHIFT 16U
#define AIROHA_QDMA_DBG_CNTR_CHNL_SHIFT 3U
#define AIROHA_QDMA_DBG_CNTR_QUEUE_SHIFT 0U
#define AIROHA_QDMA_DBG_CNTR_SRC_CPU_TX 0U
#define AIROHA_QDMA_DBG_CNTR_SRC_FWD_TX 1U
#define AIROHA_QDMA_DBG_CNTR_SRC_CPU_RX 2U
#define AIROHA_QDMA_DBG_CNTR_SRC_FWD_RX 3U
#define AIROHA_QDMA_DBG_CNTR_SRC_DROP   4U
/* 32-channel x 8-queue indirect counter memory + aging drop counter */
#define AIROHA_QDMA_DBG_CNTMEM_CFG      0x0600U
#define AIROHA_QDMA_DBG_CNTMEM_RWCMD    (1U << 31)
#define AIROHA_QDMA_DBG_CNTMEM_DONE     (1U << 30)
#define AIROHA_QDMA_DBG_CNTMEM_TYPE_SHIFT 24U /* 0=CTX, 1=FTX, 2=FRX, 3=AGEOUT */
#define AIROHA_QDMA_DBG_CNTMEM_CHNL_SHIFT 3U
#define AIROHA_QDMA_DBG_CNTMEM_QUEUE_SHIFT 0U
#define AIROHA_QDMA_DBG_CNTMEM_DATA_LO  0x0604U
#define AIROHA_QDMA_DBG_CNTMEM_DATA_HI  0x0608U
#define AIROHA_QDMA_DBG_AGING_DROP_NUM  0x0624U
#define AIROHA_QDMA_SDN_CNTR_CFG        0x0800U
/* QDMA0/QDMA1 64-bit group accounting indirect window (0x0800..0x080c) */
#define AIROHA_QDMA_ACNT_CFG            0x0800U
#define AIROHA_QDMA_ACNT_EN             (1U << 31)
#define AIROHA_QDMA_ACNT_CPU_RX_EN      (1U << 3)
#define AIROHA_QDMA_ACNT_GRP2_INC_DROP  (1U << 2)
#define AIROHA_QDMA_ACNT_GRP1_INC_DROP  (1U << 1)
#define AIROHA_QDMA_ACNT_GRP0_INC_DROP  (1U << 0)
#define AIROHA_QDMA_ACNT_PARAM          0x0804U
#define AIROHA_QDMA_ACNT_RWCMD          (1U << 31)
#define AIROHA_QDMA_ACNT_DONE           (1U << 30)
#define AIROHA_QDMA_ACNT_GRP_SHIFT      17U
#define AIROHA_QDMA_ACNT_GRP_MASK       (0x3U << 17)
#define AIROHA_QDMA_ACNT_PKT_SEL        (1U << 16)
#define AIROHA_QDMA_ACNT_IDX_MASK       0xFFFFU
#define AIROHA_QDMA_ACNT_DATA_LO        0x0808U
#define AIROHA_QDMA_ACNT_DATA_HI        0x080cU
#define AIROHA_QDMA_ACNT_G0_SLOTS_DEFAULT 63U
#define AIROHA_QDMA_ACNT_G0_SLOTS_AN7552  15U
#define AIROHA_QDMA_ACNT_G1_SLOTS       31U
#define AIROHA_QDMA_ACNT_G2_SLOTS       127U
#define AIROHA_QDMA_ACNT_G0_DISABLED    0x3fU
#define AIROHA_QDMA_ACNT_G1_DISABLED    0x1fU
#define AIROHA_QDMA_ACNT_G2_DISABLED    0x7fU
#define AIROHA_QDMA_TXMSG_METER_DISABLED 0x7fU
/* Egress TRTCM shaper (qdma_reg_7583.h:296-299,955-1000) */
#define AIROHA_QDMA_EGRESS_TRTCM_CFG    0x1010U
#define AIROHA_QDMA_EGRESS_TRTCM_PARAM  0x1014U
#define AIROHA_QDMA_EGRESS_TRTCM_DATA_LO 0x1018U
#define AIROHA_QDMA_EGRESS_TRTCM_DATA_HI 0x101cU
#define AIROHA_QDMA_TRTCM_EN            (1U << 31)
#define AIROHA_QDMA_TRTCM_FAST_TICK_MASK 0xFFFFU
#define AIROHA_QDMA_TRTCM_SLOW_RATIO_SHIFT 16U
#define AIROHA_QDMA_TRTCM_SLOW_RATIO_MASK (0x3FFFU << 16)
#define AIROHA_QDMA_TRTCM_PARA_RWCMD    (1U << 31)
#define AIROHA_QDMA_TRTCM_PARA_DONE     (1U << 30)
#define AIROHA_QDMA_TRTCM_PARA_TYPE_SHIFT 28U
#define AIROHA_QDMA_TRTCM_PARA_GRP_SHIFT 26U
#define AIROHA_QDMA_TRTCM_PARA_IDX_SHIFT 17U
#define AIROHA_QDMA_TRTCM_PARA_RATE_SHIFT 16U
#define AIROHA_QDMA_TRTCM_MISC_METER_EN (1U << 2)
#define AIROHA_QDMA_TRTCM_MISC_PKT_MODE (1U << 1)
#define AIROHA_QDMA_TRTCM_MISC_TICK_SEL (1U << 0)
#define AIROHA_QDMA_TRTCM_TOKEN_INT_SHIFT 6U
#define AIROHA_QDMA_TRTCM_TOKEN_INT_MASK (0x3FFFFU << 6)
#define AIROHA_QDMA_TRTCM_TOKEN_FRAC_MASK 0x3FU
#define AIROHA_QDMA_HWFWD_LOW_THRH_REG  0x1004U
#define AIROHA_QDMA_LMGR_INIT_CFG       0x1000U
#define AIROHA_QDMA_PSE_BUF_USAGE_CFG   0x1028U
#define AIROHA_QDMA_PSE_BUF_USAGE_CFG1  0x10d0U
#define AIROHA_QDMA_INGRESS_WRED_CFG    0x1090U
/* TXQ WRED probability & configuration (matched to patches 986-03) */
#define AIROHA_QDMA_TXQ_WRED_NORM_PROB  0x0080U
#define AIROHA_QDMA_TXQ_WRED_DEI_PROB   0x0084U
#define AIROHA_QDMA_TXQ_WRED_NORM_CFG   0x1090U
#define AIROHA_QDMA_TXQ_WRED_DEI_CFG    0x1094U
#define AIROHA_QDMA_TXQ_WRED_CFG_DFLT   0x00c398a4U
#define AIROHA_QDMA_TXQ_WRED_PROB_DFLT  0x260d0502U
/* 16-bit TXQ congestion thresholds (qdma_reg_7583.h:320-332, patches 982-01/02) */
#define AIROHA_QDMA_TXQ_CNGST_CFG       0x10a0U
#define AIROHA_QDMA_TXQ_CNGST_DROP_EN        (1U << 31)
#define AIROHA_QDMA_TXQ_CNGST_DEI_DROP_EN    (1U << 30)
#define AIROHA_QDMA_TXQ_CNGST_DYN_EN         (1U << 29)
#define AIROHA_QDMA_TXQ_CNGST_WRED_EN        (1U << 28)
#define AIROHA_QDMA_TXQ_CNGST_CFG_TRIGGER    (1U << 18)
#define AIROHA_QDMA_TXQ_CNGST_PACKET_TRIGGER (1U << 17)
#define AIROHA_QDMA_TXQ_CNGST_TIME_TRIGGER   (1U << 16)
#define AIROHA_QDMA_TXQ_CNGST_TICKSEL_MASK   0xFFFFU
#define AIROHA_QDMA_TXQ_DYN_TOTALTHR    0x10a4U
#define AIROHA_QDMA_TXQ_DYN_CHNLTHR     0x10a8U
#define AIROHA_QDMA_TXQ_DYN_QUEUETHR    0x10acU
#define AIROHA_QDMA_STATIC_THR_CFG      0x10b0U
#define AIROHA_QDMA_STATIC_QUEUE_RATIO  0x10b4U
/* Hardware Packet-Aging Head-Drop AQM (20 us ticks, 32ch x 8q masks) */
#define AIROHA_QDMA_QOS_AGING_CFG       0x10bcU
#define AIROHA_QDMA_QOS_AGING_EN        (1U << 31)
#define AIROHA_QDMA_QOS_AGING_METHOD    (1U << 30)
#define AIROHA_QDMA_QOS_AGING_FAST_REPL (1U << 29)
#define AIROHA_QDMA_QOS_AGING_TIME_MASK 0xFFFFU
#define AIROHA_QDMA_TXQ_DEI_TOTALTHR    0x10d4U
#define AIROHA_QDMA_TXQ_DEI_CHNLTHR     0x10d8U
#define AIROHA_QDMA_TXQ_DEI_QUEUETHR    0x10dcU
#define AIROHA_QDMA_TXQ_CNGST_MAX_THR_SHIFT  16U
#define AIROHA_QDMA_TXQ_CNGST_MAX_THR_MASK   (0xFFFFU << 16)
#define AIROHA_QDMA_TXQ_CNGST_MIN_THR_MASK   0xFFFFU
#define AIROHA_QDMA_TXQ_CNGST_THR(max, min) \
	((((uint32_t)(max) & 0xFFFFU) << 16) | ((uint32_t)(min) & 0xFFFFU))
/* AN7581 16K SRAM pool congestion bounds (patches 982-01 LAN / 982-02 WAN) */
#define AIROHA_QDMA_LAN_TOTAL_MAX_THR   0x3ff0U
#define AIROHA_QDMA_LAN_TOTAL_MIN_THR   0x3f00U
#define AIROHA_QDMA_LAN_CHNL_MAX_THR    0x3ff0U
#define AIROHA_QDMA_LAN_CHNL_MIN_THR    0x0400U
#define AIROHA_QDMA_WAN_TOTAL_MAX_THR   0x3999U
#define AIROHA_QDMA_WAN_TOTAL_MIN_THR   0x2e00U
#define AIROHA_QDMA_WAN_CHNL_MAX_THR    0x3999U
#define AIROHA_QDMA_WAN_CHNL_MIN_THR    0x0400U
#define AIROHA_QDMA_QUEUE_MAX_THR       0x2000U
#define AIROHA_QDMA_QUEUE_MIN_THR       0x0020U
#define AIROHA_QDMA_TXQ_CNGST_TICK_US   250U
#define AIROHA_QDMA_EGRESS_RATE_CFG     0x11c0U
#define AIROHA_QDMA_EGRESS_RATE_PARAM   0x11c4U
#define AIROHA_QDMA_EGRESS_RATE_DATA_LO 0x11c8U
#define AIROHA_QDMA_EGRESS_RATE_DATA_HI 0x11ccU
/* AN7581 32-queue SLA per-queue CIR/PIR TRTCM (4 SLA channels x 8 queues) */
#define AIROHA_QDMA_SLA_TRTCM_CFG       0x114cU
#define AIROHA_QDMA_SLA_TRTCM_PARAM     0x1150U
#define AIROHA_QDMA_SLA_TRTCM_DATA_LO   0x1154U
#define AIROHA_QDMA_SLA_TRTCM_DATA_HI   0x1158U
#define AIROHA_QDMA_SLA_CHNL_SEL        0x115cU
#define AIROHA_QDMA_SLA_MAX_CHNLS       4U
/* Per-channel x 8-queue packet-aging enable masks (0x1180..0x119c) */
#define AIROHA_QDMA_QOS_AGING_QEN(n)    (0x1180U + ((uint32_t)(n) << 2))
/* Hardware real-time per-channel egress data rates (16 regs x 2 ch = 32 ch) */
#define AIROHA_QDMA_PERCHNL_DATARATE(n) (0x1200U + ((uint32_t)(n) << 2))
#define AIROHA_QDMA_DBG_LMGR_STATUS     0x10f0U /* bits[16:0] = free descriptor count */
#define AIROHA_QDMA_DBG_LMGR_USAGE      0x10f4U
#define AIROHA_QDMA_DBG_MIN_LMGR_STATUS 0x110cU
#define AIROHA_QDMA_LMGR_FREE_DSCP_CNT  0x10f0U /* spec name, vendor-verified offset */
#define AIROHA_QDMA_LMGR_MIN_FREE_CNT   0x110cU

/*
 * QDMA_CSR_QUEUE_CLOSE_CFG: one 32-bit register covers four channels, with
 * eight per-queue disable bits for each channel. A set bit closes that
 * egress queue. Vendor truth: qdma_reg_7583.h, TXQ_DIS_* macros.
 */
#define AIROHA_QDMA_QUEUE_CLOSE_REG(ch) \
	(AIROHA_QDMA_QUEUE_CLOSE_BASE + ((uint32_t)(ch) & 0xFCU))
#define AIROHA_QDMA_QUEUE_CLOSE_SHIFT(ch) ((((uint32_t)(ch)) & 0x03U) * 8U)
#define AIROHA_QDMA_QUEUE_CLOSE_Q(q, ch) \
	(1U << ((AIROHA_QDMA_QUEUE_CLOSE_SHIFT(ch)) + ((q) & 0x07U)))
#define AIROHA_QDMA_QUEUE_CLOSE_MASK(ch) (0xFFU << AIROHA_QDMA_QUEUE_CLOSE_SHIFT(ch))

/* Ring CSR offsets, vendor truth: qdma_reg_7583.h.  RING_OFFSET(i) = i << 5. */
#define AIROHA_QDMA_TX_RING_OFFSET(i)   (((uint32_t)(i)) << 5)
#define AIROHA_QDMA_TX_DSCP_BASE_REG(i) 	(((i) < 8U) ? (0x0100U + AIROHA_QDMA_TX_RING_OFFSET(i)) : 		      (0x0b00U + AIROHA_QDMA_TX_RING_OFFSET((i) - 8U)))
#define AIROHA_QDMA_RX_DSCP_BASE_REG(i) 	(((i) < 16U) ? (0x0200U + AIROHA_QDMA_TX_RING_OFFSET(i)) : 		       (0x0e00U + AIROHA_QDMA_TX_RING_OFFSET((i) - 16U)))
#define AIROHA_QDMA_RX_RING_SIZE_REG(i) 	(((i) < 16U) ? (0x0204U + AIROHA_QDMA_TX_RING_OFFSET(i)) : 		       (0x0e04U + AIROHA_QDMA_TX_RING_OFFSET((i) - 16U)))
#define AIROHA_QDMA_RX_CPU_IDX_REG(i) 	(((i) < 16U) ? (0x0208U + AIROHA_QDMA_TX_RING_OFFSET(i)) : 		       (0x0e08U + AIROHA_QDMA_TX_RING_OFFSET((i) - 16U)))
#define AIROHA_QDMA_RX_DMA_IDX_REG(i) 	(((i) < 16U) ? (0x020cU + AIROHA_QDMA_TX_RING_OFFSET(i)) : 		       (0x0e0cU + AIROHA_QDMA_TX_RING_OFFSET((i) - 16U)))

/* Vendor truth: qdma_reg_7583.h, HWFWD_DSCP_CFG and LMGR_* fields. */
#define AIROHA_QDMA_HWFWD_PAYLOAD_2K    (0U << 28)
#define AIROHA_QDMA_HWFWD_PAYLOAD_1K    (1U << 28)
#define AIROHA_QDMA_HWFWD_PAYLOAD_512   (2U << 28)
#define AIROHA_QDMA_HWFWD_PAYLOAD_256   (3U << 28)
#define AIROHA_QDMA_LMGR_START          (1U << 31)
#define AIROHA_QDMA_LMGR_RAM_MODE_SRAM  (1U << 30)
#define AIROHA_QDMA_LMGR_FREE_MASK      0x1FFFFU
#define AIROHA_QDMA_TXQ_MIN_DSCP_THRH   0x1008U
#define AIROHA_QDMA_TXWRR_MODE_CFG      0x1020U
#define AIROHA_QDMA_TXWRR_WEIGHT_CFG    0x1024U
#define AIROHA_QDMA_TXWRR_WEIGHT_SCALE  (1U << 31)
#define AIROHA_QDMA_TXWRR_WEIGHT_BYTE   (1U << 3)
#define AIROHA_QDMA_TXWRR_RWCMD         (1U << 31)
#define AIROHA_QDMA_TXWRR_RWCMD_DONE    (1U << 30)
#define AIROHA_QDMA_TXWRR_WEIGHT(ch, q, w) 	(((uint32_t)(ch) & 0x1FU) << 19 | (((uint32_t)(q) & 0x07U) << 16) | 	 ((uint32_t)(w) & 0xFFFFU))
#define AIROHA_QDMA_TXWRR_RW_VALUE_MASK 0xFFFFU
#define AIROHA_QDMA_PERCHNL_QOS_MODE(i) (0x1040U + ((uint32_t)(i) << 2))
#define AIROHA_QDMA_TXQOS_MODE_MASK(q)  (0x7U << ((((uint32_t)(q)) & 0x7U) << 2))
#define AIROHA_QDMA_TXQOS_MODE_VAL(q, mode) 	(((uint32_t)(mode) & 0x7U) << ((((uint32_t)(q)) & 0x7U) << 2))

/* Vendor truth: qdma_reg_7583.h, QDMA_CSR_PSE_BUF_USAGE_CFG/CFG1 fields. */
#define AIROHA_QDMA_PSE_BUF_FLOW_CTRL    (1U << 31)
#define AIROHA_QDMA_PSE_BUF_ESTIMATE_EN  (1U << 29)
#define AIROHA_QDMA_PSE_BUF_FAST_EST     (1U << 28)
#define AIROHA_QDMA_PSE_BUF_PKTOVH_MASK  0xFFU
/*
 * QDMA_CSR_PSE_BUF_USAGE_CFG1 threshold fields are 11 bits wide (mask 0x7ff).
 * Do not define or truncate >11-bit limits here; program only the verified
 * HWFWD_LOW_THRH watermark and PSE_BUF_USAGE_CFG control bits.
 */
#define AIROHA_QDMA_PSE_BUF_CFG1_FIELD_MASK 0x7FFU

/* GLB_CFG bits */
#define AIROHA_QDMA_GLB_TX_DMA_EN       (1U << 0)
#define AIROHA_QDMA_GLB_TX_DMA_BUSY     (1U << 1)
#define AIROHA_QDMA_GLB_RX_DMA_EN       (1U << 2)
#define AIROHA_QDMA_GLB_RX_DMA_BUSY     (1U << 3)

/* Mandatory Anti-Starvation Watermarks for 16K HWFWD Pool */
#define AIROHA_QDMA_HWFWD_DSCP_16K      16384U
#define AIROHA_QDMA_HWFWD_LOW_THRH      256U
#define AIROHA_QDMA_VIP_RX_RING_IDX     15U     /* Dedicated non-drop ring for OMCI/MPCP/LCP */

/* 8-Byte TX Descriptor Message for Ethernet & xPON (GPON/XGS-PON/10G-EPON) */
struct airoha_qdma_tx_msg {
	/* Word 0 */
	uint32_t queue       : 3;  /* Egress QoS Queue 0..7 */
	uint32_t channel     : 5;  /* PON: T-CONT slot 0..31; LAN: Switch channel */
	uint32_t oam         : 1;  /* 1 = PLOAM / OMCI / MPCP OAM control cell */
	uint32_t ptp         : 1;
	uint32_t resv0       : 2;
	uint32_t gem_or_llid : 12; /* 12-bit GPON/XGS-PON GEM Port ID or EPON LLID */
	uint32_t dei         : 1;
	uint32_t tse         : 1;
	uint32_t tsid        : 5;
	uint32_t ico         : 1;  /* IPv4 checksum offload */
	/* Word 1 */
	uint32_t uco         : 1;  /* UDP checksum offload */
	uint32_t tco         : 1;  /* TCP checksum offload */
	uint32_t tso         : 1;  /* TCP Segmentation Offload */
	uint32_t fast        : 1;
	uint32_t fport       : 4;  /* Target PSE Port (e.g. AIROHA_FP_GDMA2 = 2) */
	uint32_t mtr_grp     : 7;
	uint32_t acnt_grp    : 11;
	uint32_t nodrop      : 1;  /* 1 = VIP control packet, bypass tail-drop/WRED */
	uint32_t resv1       : 5;
};

/* 32-Byte Unified QDMA Ring Descriptor (supports 16B RX Msg & 8B TX Msg) */
struct airoha_qdma_desc {
	uint32_t rsv0;
	struct {
		uint32_t ctx_ring : 1;
		uint32_t ctx_idx  : 15;
		uint32_t pkt_len  : 14;
		uint32_t more     : 1; /* Scatter-gather continuation */
		uint32_t done     : 1; /* 1 = Owned by CPU / DMA completed */
	} ctrl;
	uint32_t pkt_phys_addr;
	uint32_t next_idx;
	union {
		struct airoha_qdma_tx_msg tx_msg;
		uint32_t                  msg_words[4];
	};
};

_Static_assert(sizeof(struct airoha_qdma_tx_msg) == 8,  "QDMA TX msg must be 8B");
_Static_assert(sizeof(struct airoha_qdma_desc)   == 32, "QDMA descriptor must be 32B");

#endif /* AIROHA_QDMA_HW_H */