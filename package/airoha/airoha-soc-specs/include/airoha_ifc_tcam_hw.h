/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Shared IFC TCAM rule / action bit layout (little-endian).
 * Promoted from local driver definitions into airoha-soc-specs/include.
 */
#ifndef AIROHA_IFC_LOCAL_H
#define AIROHA_IFC_LOCAL_H
#ifndef __KERNEL__
#ifndef BIT
#define BIT(x) (1U << (x))
#endif
#endif

/* rule word 0 (type0 / type1): validity and rule type */
#define IFC_R0_IPV6_VLD			BIT(0)
#define IFC_R0_IPV4_VLD			BIT(1)
#define IFC_R0_OUTTER_IPV6		BIT(2)
#define IFC_R0_OUTTER_IPV4		BIT(3)
#define IFC_R0_SPT_EQ_DPT		BIT(4)
#define IFC_R0_SIP_EQ_DIP		BIT(5)	/* type0/1; type2: SIP6_EQ_DIP6 */
#define IFC_R0_RULE_TYPE_SHIFT		6
#define IFC_R0_RULE_TYPE_MASK		(0x3U << 6)
#define IFC_RULE_TYPE0			0U
#define IFC_RULE_TYPE1			1U
#define IFC_RULE_TYPE2			2U

/* type0 word 1: L2 match fields */
#define IFC_T0_W1_VPM1_SHIFT		0
#define IFC_T0_W1_VPM0_SHIFT		2
#define IFC_T0_W1_VLAN1_VLD		BIT(4)
#define IFC_T0_W1_VLAN0_VLD		BIT(5)
#define IFC_T0_W1_DMAC_TYPE_SHIFT	8
#define IFC_T0_W1_IS_PPPOE		BIT(10)
#define IFC_T0_W1_LLC_OTHER		BIT(11)
#define IFC_T0_W1_SNAP			BIT(12)
#define IFC_T0_W1_GEM_LLID_SHIFT	16
#define IFC_T0_W1_GEM_LLID_MASK		0xFFFF0000U

/* type0 word 2: vid0/pbit0/vid1/pbit1 */
#define IFC_T0_W2_PBIT1_SHIFT		0
#define IFC_T0_W2_VID1_SHIFT		4
#define IFC_T0_W2_PBIT0_SHIFT		16
#define IFC_T0_W2_VID0_SHIFT		20

/* type0 word 3: etype (low 16) and PPPoE session (high 16) */
#define IFC_T0_W3_ETYPE_SHIFT		0
#define IFC_T0_W3_ETYPE_MASK		0xFFFFU
#define IFC_T0_W3_PPPOE_SESSION_SHIFT	16

/* type1 word 1: L4 fields */
#define IFC_T1_W1_L4_PROTO_SHIFT	0
#define IFC_T1_W1_L4_PROTO_MASK		0xFFU
#define IFC_T1_W1_L4_PROTO_VLD		BIT(8)
#define IFC_T1_W1_L4_PORT_VLD		BIT(9)
#define IFC_T1_W1_TCP_FLAGS_SHIFT	17
#define IFC_T1_W1_TCP_FLAGS_MASK	(0x1FFU << 17)
#define IFC_T1_W1_SA_ID_SHIFT		26

/* type1 word 2: dport low 16, sport high 16 */
#define IFC_T1_W2_DPORT_SHIFT		0
#define IFC_T1_W2_SPORT_SHIFT		16

/* type1 word 7: proto/dscp/tc/next_header */
#define IFC_T1_W7_IP_PROTO_SHIFT	0
#define IFC_T1_W7_DSCP_SHIFT		8
#define IFC_T1_W7_TRAFFIC_CLASS_SHIFT	16
#define IFC_T1_W7_NEXT_HEADER_SHIFT	24

/* action word 0 */
#define IFC_ACT_W0_RATE_ID_SHIFT	0
#define IFC_ACT_W0_MIB_ID_SHIFT		16
#define IFC_ACT_W0_MIB_ID_MASK		(0x1FU << 16)
#define IFC_ACT_W0_RATE_ONLY		BIT(25)
#define IFC_ACT_W0_RATE_EN		BIT(26)
#define IFC_ACT_W0_MIB_EN		BIT(27)
#define IFC_ACT_W0_FORCE_CPU		BIT(28)
#define IFC_ACT_W0_REVERSE		BIT(29)
#define IFC_ACT_W0_RULE_END		BIT(30)
#define IFC_ACT_W0_RULE_EN		BIT(31)

/* action word 1 */
#define IFC_ACT_W1_ENABLE_H_SHIFT	0
#define IFC_ACT_W1_OWF			BIT(9)
#define IFC_ACT_W1_NBQ_SHIFT		10

/* action word 2 */
#define IFC_ACT_W2_VID1_SHIFT		0
#define IFC_ACT_W2_PCP1_SHIFT		12
#define IFC_ACT_W2_FQOS			BIT(22)
#define IFC_ACT_W2_FAST			BIT(23)
#define IFC_ACT_W2_MC			BIT(24)
#define IFC_ACT_W2_KPCP			BIT(25)
#define IFC_ACT_W2_DPI			BIT(26)
#define IFC_ACT_W2_ENABLE_LOW_SHIFT	27

/*
 * Action field enable masks:
 * actions 0..4 occupy enable_low (act[2] bits 27..31); actions 5..13 occupy
 * enable_h (act[1] bits 0..8).  ForceCPU/MIB/RateLimit/OWF live in act[0]/act[1].
 */
#define IFC_ACT_EN_LOW_CHN		BIT(0)
#define IFC_ACT_EN_LOW_FORCE_PORT	BIT(1)
#define IFC_ACT_EN_LOW_SP_TAG		BIT(2)
#define IFC_ACT_EN_LOW_METER_GRP	BIT(3)
#define IFC_ACT_EN_LOW_ACNT_GRP		BIT(4)
#define IFC_ACT_W2_EN_CHN		(IFC_ACT_EN_LOW_CHN << IFC_ACT_W2_ENABLE_LOW_SHIFT)
#define IFC_ACT_W2_EN_FORCE_PORT	(IFC_ACT_EN_LOW_FORCE_PORT << IFC_ACT_W2_ENABLE_LOW_SHIFT)

#define IFC_ACT_EN_H_DSCP		BIT(0)
#define IFC_ACT_EN_H_TC			BIT(1)
#define IFC_ACT_EN_H_VLAN0		BIT(2)
#define IFC_ACT_EN_H_VLAN1		BIT(3)
#define IFC_ACT_EN_H_FQOS		BIT(4)
#define IFC_ACT_EN_H_FAST		BIT(5)
#define IFC_ACT_EN_H_MC			BIT(6)
#define IFC_ACT_EN_H_KPCP		BIT(7)
#define IFC_ACT_EN_H_DPI		BIT(8)

/* action word 3 */
#define IFC_ACT_W3_DSCP_SHIFT		0
#define IFC_ACT_W3_DSCP_MASK		0xFFU
#define IFC_ACT_W3_TRAFFIC_CLASS_SHIFT	8
#define IFC_ACT_W3_VID0_SHIFT		16
#define IFC_ACT_W3_PCP0_SHIFT		28

/* action word 4 */
#define IFC_ACT_W4_METER_GRP0_SHIFT	0
#define IFC_ACT_W4_NDP			BIT(7)
#define IFC_ACT_W4_METER_GRP1_SHIFT	8
#define IFC_ACT_W4_ACNT_GRP0_SHIFT	13
#define IFC_ACT_W4_ACNT_GRP1_SHIFT	19
#define IFC_ACT_W4_ACNT_GRP2_SHIFT	24

/* action word 5: CPU ring / force port */
#define IFC_ACT_W5_CHNL_SHIFT		0
#define IFC_ACT_W5_CHNL_MASK		0xFFU
#define IFC_ACT_W5_FORCE_PORT_SHIFT	8
#define IFC_ACT_W5_FORCE_PORT_MASK	(0xFU << 8)
#define IFC_ACT_W5_FORCE_PORT_CPU	0U
#define IFC_ACT_W5_SP_TAG_SHIFT		12
#define IFC_ACT_W5_METER_GRP2_SHIFT	28

/* VIP_EN bits */
#define IFC_VIP_EN_ENABLE		BIT(0)
#define IFC_VIP_EN_TYPE_SHIFT		1
#define IFC_VIP_EN_SPEN			BIT(4)
#define IFC_VIP_EN_DPEN			BIT(5)
#define IFC_VIP_EN_CPU			BIT(7)
#define IFC_VIP_TYPE_ETHERTYPE		0U
#define IFC_VIP_TYPE_PPP_PROTO		1U
#define IFC_VIP_TYPE_IP_PROTO		2U
#define IFC_VIP_TYPE_L4_PORT		4U

/* QDMA1 WRR weight handshake */
#define IFC_QDMA_WRR_VALUE_SHIFT	0
#define IFC_QDMA_WRR_VALUE_MASK		0xFFFFU
#define IFC_QDMA_WRR_QUEUE_SHIFT	16
#define IFC_QDMA_WRR_CHNL_SHIFT		19
#define IFC_QDMA_WRR_RWCMD		BIT(31)
#define IFC_QDMA_WRR_DONE		BIT(30)
#define IFC_QDMA_TXQOS_MODE_WRR8	0U

#endif /* AIROHA_IFC_LOCAL_H */
