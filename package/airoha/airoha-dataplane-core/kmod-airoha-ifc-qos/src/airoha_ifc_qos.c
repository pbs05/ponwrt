// SPDX-License-Identifier: GPL-2.0-only
/*
 * Airoha IFC / FE-VIP QoS and control-plane cage driver.
 *
 * Owns IFC TCAM slots 0..7 plus FE_VIP slots 22..29 (non-removable
 * control-plane cage, leaving airoha_eth FE_VIP slots 3..12 and 19..21
 * untouched) and exposes TCAM slots 8..63, 16 UDF extractors,
 * 64 hardware counters, first-packet DPI marking and QDMA WRR weights
 * through Generic Netlink family "airoha_qos", plus read-only chip
 * caps / FE status / PCS telemetry through family "airoha_soc".
 *
 * Hardware access is limited to the IFC indirect table protocol from
 * airoha-soc-specs/include/airoha_ifc_hw.h, the paired UDF selector
 * registers, the FE_VIP table and the QDMA1 WRR/TXQOS registers.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/bitmap.h>
#include <linux/math64.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/rtnetlink.h>
#include <linux/genetlink.h>
#include <net/genetlink.h>
#include <net/net_namespace.h>

#include "airoha_soc_map.h"
#include "airoha_hw_extra.h"
#include "airoha_ifc_hw.h"
#include "airoha_ppe_hw_extra.h"
#include "airoha_qdma_hw.h"
#include "airoha_netlink_uapi.h"
#include "airoha_dp_local.h"
#include "airoha_ifc_tcam_hw.h"

#define IFC_VIP_SLOTS		AIROHA_NL_IFC_VIP_SLOTS		/* 0..7 */
#define IFC_FE_VIP_BASE		22U				/* 22..29, clear of airoha_eth */
#define IFC_FE_VIP_SLOTS	8U				/* 22..29 */
#define IFC_FIRST_USER_SLOT	AIROHA_NL_IFC_FIRST_USER_SLOT	/* 8 */
#define IFC_SLOTS		AIROHA_NL_IFC_SLOTS		/* 64 */
#define IFC_VIP_RING		15U
#define IFC_MAX_DPI_RULES	16U
#define IFC_MAX_HOST_RULES	32U

/* Built-in first-packet DPI app signatures (L4 protocol + destination port). */
static const struct ifc_dpi_sig {
	const char *name;
	u8 l4_proto;
	u16 dport;
} ifc_dpi_sigs[] = {
	{ "http", 6, 80 }, { "https", 6, 443 }, { "tls", 6, 443 },
	{ "quic", 17, 443 }, { "dns", 17, 53 }, { "ssh", 6, 22 },
	{ "smtp", 6, 25 }, { "ntp", 17, 123 }, { "rtsp", 6, 554 },
	{ "youtube", 6, 443 }, { "netflix", 6, 443 }, { "tiktok", 6, 443 },
	{ "zoom", 17, 8801 },
};

struct ifc_dpi_rule {
	bool used;
	char name[AIROHA_NL_MAX_APP_NAME_LEN];
	u32 dscp;
	u32 rate_kbps;
	u8 slot;
	u8 mib_id;
};

struct ifc_udf_cfg {
	bool configured;
	u8 base;
	u32 offset;
	u32 length;
	u32 mask;
};

/*
 * Per-MAC policy table (up to 32 LAN hosts) wired to QDMA1 (WAN uplink)
 * and QDMA0 (LAN downlink) Grp0 hardware ingress flow TRTCM meters (slots 0..31).
 */
struct ifc_host_rule {
	bool used;
	u8 mac[ETH_ALEN];
	u32 up_kbps;
	u32 down_kbps;
	u64 tx_packets;
	u64 tx_bytes;
	u64 rx_packets;
	u64 rx_bytes;
};

struct airoha_ifc {
	struct device *dev;
	void __iomem *fe;
	void __iomem *qdma0;
	void __iomem *qdma1;
	void __iomem *scu;		/* chip ID / variant for airoha_soc caps */
	struct mutex lock;		/* serializes indirect table access */
	DECLARE_BITMAP(user_used, IFC_SLOTS);
	struct ifc_udf_cfg udf[AIROHA_NL_UDF_COUNT];
	struct ifc_dpi_rule dpi[IFC_MAX_DPI_RULES];
	struct ifc_host_rule hosts[IFC_MAX_HOST_RULES];
	u64 shaper_bps[AIROHA_NL_QDMA_CHANNELS];
	u64 shaper_bps_lan[AIROHA_NL_QDMA_CHANNELS];
	u64 sla_bps[2][AIROHA_QDMA_SLA_MAX_CHNLS][AIROHA_NL_QDMA_QUEUES_PER_CHANNEL];
	s8 sla_ch[2][AIROHA_QDMA_SLA_MAX_CHNLS];
	struct proc_dir_entry *proc_stats;
	struct proc_dir_entry *proc_hosts;
	struct proc_dir_entry *proc_aqm;
	u32 omci_gem;
	u32 vip_hits_max;
};

static struct airoha_ifc *g_ifc;

static unsigned int omci_gem = 0xFFFF;
module_param(omci_gem, uint, 0444);
MODULE_PARM_DESC(omci_gem, "OMCI GEM port / LLID programmed into VIP TCAM rule 0");

/* ---------------------------------------------------------------------- */
/* IFC indirect table access                                              */
/* ---------------------------------------------------------------------- */

static int ifc_table_rw(struct airoha_ifc *ifc, u8 sel, u8 cmd, u16 id,
			u8 ofst, u32 data[4])
{
	void __iomem *c = ifc->fe + AIROHA_FE_IFC_CTRL_REG;
	u32 ctrl;
	int i, ret;

	if (cmd == AIROHA_IFC_CMD_WRITE) {
		for (i = 0; i < 4; i++)
			iowrite32(data[i], ifc->fe + AIROHA_FE_IFC_DATA0_REG +
				  (i << 2));
		dma_wmb();
	}

	/* clear a possibly latched ACK from a previous transfer */
	iowrite32(0, c);
	wmb();

	ctrl = AIROHA_IFC_CTRL_REQ |
	       ((u32)(cmd & 0x3U) << AIROHA_IFC_CTRL_CMD_SHIFT) |
	       ((u32)(sel & 0x7U) << AIROHA_IFC_CTRL_SEL_SHIFT) |
	       ((u32)(ofst & 0xFU) << AIROHA_IFC_CTRL_OFST_SHIFT) |
	       ((u32)(id & 0x1FFU) << AIROHA_IFC_CTRL_ID_SHIFT);
	iowrite32(ctrl, c);

	ret = readl_poll_timeout(c, ctrl, ctrl & AIROHA_IFC_CTRL_ACK, 10, 1000);
	if (ret)
		return -ETIMEDOUT;

	if (cmd == AIROHA_IFC_CMD_READ) {
		for (i = 0; i < 4; i++)
			data[i] = ioread32(ifc->fe + AIROHA_FE_IFC_DATA0_REG +
					   (i << 2));
	}
	return 0;
}

/* ofst is a word offset (0, 4, 8) per the 4-word data window contract. */
static int ifc_write_words(struct airoha_ifc *ifc, u8 sel, u16 id,
			   const u32 *words, unsigned int nwords)
{
	u32 chunk[4];
	unsigned int off;
	int ret;

	for (off = 0; off < nwords; off += 4) {
		memset(chunk, 0, sizeof(chunk));
		memcpy(chunk, words + off,
		       min_t(unsigned int, 4, nwords - off) * sizeof(u32));
		ret = ifc_table_rw(ifc, sel, AIROHA_IFC_CMD_WRITE, id,
				   (u8)off, chunk);
		if (ret)
			return ret;
	}
	return 0;
}

static int ifc_rule_write(struct airoha_ifc *ifc, u16 slot,
			  const u32 rule[AIROHA_IFC_RULE_WORDS],
			  const u32 act[AIROHA_IFC_ACTION_WORDS])
{
	int ret;

	/* action first: rule_en comes from the action table, so the rule
	 * never becomes active before its action is in place.
	 */
	ret = ifc_write_words(ifc, AIROHA_IFC_SEL_ACT, slot, act,
			      AIROHA_IFC_ACTION_WORDS);
	if (ret)
		return ret;
	return ifc_write_words(ifc, AIROHA_IFC_SEL_TCAM, slot, rule,
			       AIROHA_IFC_RULE_WORDS);
}

static int ifc_rule_clear(struct airoha_ifc *ifc, u16 slot)
{
	u32 zero_act[AIROHA_IFC_ACTION_WORDS] = { 0 };
	u32 zero_rule[AIROHA_IFC_RULE_WORDS] = { 0 };
	int ret;

	ret = ifc_write_words(ifc, AIROHA_IFC_SEL_ACT, slot, zero_act,
			      AIROHA_IFC_ACTION_WORDS);
	if (ret)
		return ret;
	return ifc_write_words(ifc, AIROHA_IFC_SEL_TCAM, slot, zero_rule,
			       AIROHA_IFC_RULE_WORDS);
}

static int ifc_read_mib_locked(struct airoha_ifc *ifc, u32 idx, u64 *packets,
			       u64 *bytes)
{
	u32 d[4];
	u32 bytes_hi;
	int ret;

	ret = ifc_table_rw(ifc, AIROHA_IFC_SEL_MIB, AIROHA_IFC_CMD_READ,
			   idx, 0, d);
	if (ret)
		return ret;
	/*
	 * Live AN7581 (XG2010G) testing of /proc/net/airoha_qos_stats showed
	 * that AIROHA_FE_IFC_DATA3_REG (d[3]) bits [31:24] echo the 5-bit
	 * hardware MIB slot index ((idx & 0x1F) << 24), causing empty slots
	 * 1..31 and 33..63 to report bytes = (idx & 0x1F) << 56 (72 PB..2.2 EB).
	 * Mask the echoed index byte when it matches idx & 0x1F or idx & 0xFF.
	 */
	bytes_hi = d[3];
	if (((bytes_hi >> 24) & 0xFFU) == (idx & 0x1FU) ||
	    ((bytes_hi >> 24) & 0xFFU) == (idx & 0xFFU))
		bytes_hi &= 0x00FFFFFFU;
	*packets = ((u64)d[1] << 32) | d[0];
	*bytes = ((u64)bytes_hi << 32) | d[2];
	return 0;
}

static int ifc_read_mib(struct airoha_ifc *ifc, u32 idx, u64 *packets,
			u64 *bytes)
{
	int ret;

	mutex_lock(&ifc->lock);
	ret = ifc_read_mib_locked(ifc, idx, packets, bytes);
	mutex_unlock(&ifc->lock);
	return ret;
}

/* ---------------------------------------------------------------------- */
/* VIP cage construction                                                  */
/* ---------------------------------------------------------------------- */

static void ifc_vip_build_action(u32 act[AIROHA_IFC_ACTION_WORDS], u8 mib_id,
				 u8 ring)
{
	memset(act, 0, AIROHA_IFC_ACTION_WORDS * sizeof(u32));
	act[0] = IFC_ACT_W0_RULE_EN | IFC_ACT_W0_RULE_END |
		 IFC_ACT_W0_FORCE_CPU | IFC_ACT_W0_MIB_EN |
		 ((u32)(mib_id & 0x1F) << IFC_ACT_W0_MIB_ID_SHIFT);
	/* Enable CHN (Ring ID) + ForcePort (CPU port 0) in enable_low bits[1:0]. */
	act[2] = IFC_ACT_W2_EN_CHN | IFC_ACT_W2_EN_FORCE_PORT;
	act[4] = IFC_ACT_W4_NDP;
	act[5] = ((u32)ring & IFC_ACT_W5_CHNL_MASK) |
		 (IFC_ACT_W5_FORCE_PORT_CPU << IFC_ACT_W5_FORCE_PORT_SHIFT);
}

static void ifc_vip_set(struct airoha_ifc *ifc, unsigned int slot, u32 patn,
			u32 en)
{
	/* pattern first, enable register last */
	iowrite32(patn, ifc->fe + AIROHA_FE_VIP_PATN_REG(slot));
	wmb();
	iowrite32(en, ifc->fe + AIROHA_FE_VIP_EN_REG(slot));
}

static void ifc_program_vip_table(struct airoha_ifc *ifc)
{
	unsigned int base = IFC_VIP_EN_CPU | IFC_VIP_EN_ENABLE;

	/*
	 * Use FE_VIP slots 22..29 so airoha_eth's pre-programmed slots
	 * (3..4, 6..12, 19..21 including PPP_LCP, PPP_IPCP, BOOTP 67/68)
	 * are never overwritten.  Do not trap generic ICMPv4/ICMPv6 here.
	 */
	/* slot 22: ARP */
	ifc_vip_set(ifc, IFC_FE_VIP_BASE + 0, 0x0806,
		    base | (IFC_VIP_TYPE_ETHERTYPE << 1));
	/* slot 23: PPPoE discovery */
	ifc_vip_set(ifc, IFC_FE_VIP_BASE + 1, 0x8863,
		    base | (IFC_VIP_TYPE_ETHERTYPE << 1));
	/* slot 24: PPP LCP */
	ifc_vip_set(ifc, IFC_FE_VIP_BASE + 2, 0xc021,
		    base | (IFC_VIP_TYPE_PPP_PROTO << 1));
	/* slot 25: PPP CHAP */
	ifc_vip_set(ifc, IFC_FE_VIP_BASE + 3, 0xc223,
		    base | (IFC_VIP_TYPE_PPP_PROTO << 1));
	/* slot 26: DHCPv4 client source port 68 (vendor PATN layout:
	 * destination port in [31:16], source port in [15:0]).
	 */
	ifc_vip_set(ifc, IFC_FE_VIP_BASE + 4, 68, base | IFC_VIP_EN_SPEN |
		    (IFC_VIP_TYPE_L4_PORT << 1));
	/* slot 27: DHCPv6 client source port 546 */
	ifc_vip_set(ifc, IFC_FE_VIP_BASE + 5, 546, base | IFC_VIP_EN_SPEN |
		    (IFC_VIP_TYPE_L4_PORT << 1));
	/* slot 28: DHCPv4 server->client destination port 68 */
	ifc_vip_set(ifc, IFC_FE_VIP_BASE + 6, 68U << 16, base | IFC_VIP_EN_DPEN |
		    (IFC_VIP_TYPE_L4_PORT << 1));
	/* slot 29: DHCPv6 server->client destination port 546 */
	ifc_vip_set(ifc, IFC_FE_VIP_BASE + 7, 546U << 16, base | IFC_VIP_EN_DPEN |
		    (IFC_VIP_TYPE_L4_PORT << 1));
}

static void ifc_rule_build_type0(u32 r[AIROHA_IFC_RULE_WORDS], u32 word1,
				 u32 word3)
{
	memset(r, 0, AIROHA_IFC_RULE_WORDS * sizeof(u32));
	r[0] = IFC_RULE_TYPE0 << IFC_R0_RULE_TYPE_SHIFT;
	r[1] = word1;
	r[3] = word3;
}

static void ifc_rule_build_type1(u32 r[AIROHA_IFC_RULE_WORDS], u32 word0,
				 u32 word1, u32 word2, u32 word7)
{
	memset(r, 0, AIROHA_IFC_RULE_WORDS * sizeof(u32));
	r[0] = (IFC_RULE_TYPE1 << IFC_R0_RULE_TYPE_SHIFT) | word0;
	r[1] = word1;
	r[2] = word2;
	r[7] = word7;
}

/*
 * Program the non-removable control-plane cage.  Slot budget:
 *   0 OMCI GEM port             5 ARP
 *   1 MPCP 0x8808               6 (reserved; no generic ICMPv6 redirect)
 *   2 OAM 0x8809                7 DHCPv4 UDP 68 -> 67
 *   3 PPPoE discovery 0x8863
 *   4 IGMP (IPv4 proto 2)
 *
 * DHCPv4/DHCPv6 are additionally covered by FE_VIP slots 26..29.
 * Generic ICMPv4/ICMPv6 are intentionally excluded so ICMP floods cannot
 * exhaust the 128-descriptor VIP ring 15.
 */
static int ifc_program_vip_rules(struct airoha_ifc *ifc)
{
	const u32 ring = IFC_VIP_RING;
	u32 rule[AIROHA_IFC_RULE_WORDS];
	u32 act[AIROHA_IFC_ACTION_WORDS];
	unsigned int slot;
	int ret;

	for (slot = 0; slot < IFC_VIP_SLOTS; slot++) {
		ret = ifc_rule_clear(ifc, slot);
		if (ret)
			return ret;
	}

	/* 0: OMCI GEM port (leave disabled until a valid 12-bit GEM is set) */
	if (ifc->omci_gem < 4096U) {
		ifc_rule_build_type0(rule,
				     ((u32)ifc->omci_gem) << IFC_T0_W1_GEM_LLID_SHIFT,
				     0);
		ifc_vip_build_action(act, 0, ring);
		ret = ifc_rule_write(ifc, 0, rule, act);
		if (ret)
			return ret;
	}

	/* 1: MPCP 0x8808 */
	ifc_rule_build_type0(rule, 0, 0x8808);
	ifc_vip_build_action(act, 1, ring);
	ret = ifc_rule_write(ifc, 1, rule, act);
	if (ret)
		return ret;

	/* 2: OAM 0x8809 */
	ifc_rule_build_type0(rule, 0, 0x8809);
	ifc_vip_build_action(act, 2, ring);
	ret = ifc_rule_write(ifc, 2, rule, act);
	if (ret)
		return ret;

	/* 3: PPPoE discovery */
	ifc_rule_build_type0(rule, 0, 0x8863);
	ifc_vip_build_action(act, 3, ring);
	ret = ifc_rule_write(ifc, 3, rule, act);
	if (ret)
		return ret;

	/* 4: IGMP (IPv4 protocol 2; PPP LCP/CHAP trapped by FE_VIP 24/25) */
	ifc_rule_build_type1(rule, IFC_R0_IPV4_VLD,
			     2U | IFC_T1_W1_L4_PROTO_VLD, 0, 0);
	ifc_vip_build_action(act, 4, ring);
	ret = ifc_rule_write(ifc, 4, rule, act);
	if (ret)
		return ret;

	/* 5: ARP */
	ifc_rule_build_type0(rule, 0, 0x0806);
	ifc_vip_build_action(act, 5, ring);
	ret = ifc_rule_write(ifc, 5, rule, act);
	if (ret)
		return ret;

	/* 6: left cleared — do not divert generic ICMPv6 floods to ring 15 */

	/* 7: DHCPv4 UDP sport 68 dport 67 */
	ifc_rule_build_type1(rule, IFC_R0_IPV4_VLD,
			     17U | IFC_T1_W1_L4_PROTO_VLD | IFC_T1_W1_L4_PORT_VLD,
			     (67U << IFC_T1_W2_DPORT_SHIFT) |
			     (68U << IFC_T1_W2_SPORT_SHIFT), 0);
	ifc_vip_build_action(act, 7, ring);
	return ifc_rule_write(ifc, 7, rule, act);
}

/* ---------------------------------------------------------------------- */
/* Generic Netlink "airoha_qos"                                           */
/* ---------------------------------------------------------------------- */

static const struct nla_policy qos_policy[AIROHA_QOS_A_MAX + 1] = {
	[AIROHA_QOS_A_SLOT] = { .type = NLA_U32 },
	[AIROHA_QOS_A_PRIORITY] = { .type = NLA_U32 },
	[AIROHA_QOS_A_TCAM_WORDS] = { .type = NLA_BINARY,
				       .len = AIROHA_NL_TCAM_WORDS * 4 },
	[AIROHA_QOS_A_ACTION_WORDS] = { .type = NLA_BINARY,
					.len = AIROHA_NL_ACTION_WORDS * 4 },
	[AIROHA_QOS_A_UDF_INDEX] = { .type = NLA_U32 },
	[AIROHA_QOS_A_UDF_OFFSET] = { .type = NLA_U32 },
	[AIROHA_QOS_A_UDF_LENGTH] = { .type = NLA_U32 },
	[AIROHA_QOS_A_UDF_MASK] = { .type = NLA_U32 },
	[AIROHA_QOS_A_APP_NAME] = { .type = NLA_NUL_STRING,
				    .len = AIROHA_NL_MAX_APP_NAME_LEN },
	[AIROHA_QOS_A_DSCP] = { .type = NLA_U32 },
	[AIROHA_QOS_A_RATE_KBPS] = { .type = NLA_U32 },
	[AIROHA_QOS_A_CHANNEL] = { .type = NLA_U32 },
	[AIROHA_QOS_A_QUEUE] = { .type = NLA_U32 },
	[AIROHA_QOS_A_WEIGHT] = { .type = NLA_U32 },
	[AIROHA_QOS_A_SHAPER_BPS] = { .type = NLA_U64 },
};

static struct genl_family airoha_qos_genl_family;

static int qos_reply_attrs(struct genl_info *info,
			   int (*fill)(struct sk_buff *skb, void *arg),
			   void *arg)
{
	struct sk_buff *msg;
	void *hdr;

	msg = genlmsg_new(NLMSG_GOODSIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put(msg, info->snd_portid, info->snd_seq,
			  &airoha_qos_genl_family, 0, info->genlhdr->cmd);
	if (!hdr) {
		nlmsg_free(msg);
		return -ENOMEM;
	}
	if (fill(msg, arg)) {
		genlmsg_cancel(msg, hdr);
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

struct qos_ack_slot {
	u32 slot;
};

static int qos_fill_slot(struct sk_buff *skb, void *arg)
{
	struct qos_ack_slot *a = arg;

	return nla_put_u32(skb, AIROHA_QOS_A_SLOT, a->slot);
}

/* ---- TCAM rule management -------------------------------------------- */

static int ifc_user_slot_alloc(struct airoha_ifc *ifc, u32 *slot)
{
	unsigned int idx = find_next_zero_bit(ifc->user_used, IFC_SLOTS,
					      IFC_FIRST_USER_SLOT);

	if (idx >= IFC_SLOTS)
		return -ENOSPC;
	set_bit(idx, ifc->user_used);
	*slot = idx;
	return 0;
}

static void ifc_user_slot_free(struct airoha_ifc *ifc, u32 slot)
{
	if (slot >= IFC_FIRST_USER_SLOT && slot < IFC_SLOTS)
		clear_bit(slot, ifc->user_used);
}

static int qos_add_ifc_rule_doit(struct sk_buff *skb, struct genl_info *info)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	struct qos_ack_slot ack;
	const u32 *rule, *act;
	u32 slot;
	int ret;

	if (!ifc)
		return -ENODEV;
	if (!info->attrs[AIROHA_QOS_A_SLOT] ||
	    !info->attrs[AIROHA_QOS_A_TCAM_WORDS] ||
	    !info->attrs[AIROHA_QOS_A_ACTION_WORDS])
		return -EINVAL;
	slot = nla_get_u32(info->attrs[AIROHA_QOS_A_SLOT]);
	if (slot < IFC_FIRST_USER_SLOT || slot >= IFC_SLOTS)
		return -EPERM;
	if (nla_len(info->attrs[AIROHA_QOS_A_TCAM_WORDS]) !=
	    AIROHA_NL_TCAM_WORDS * 4 ||
	    nla_len(info->attrs[AIROHA_QOS_A_ACTION_WORDS]) !=
	    AIROHA_NL_ACTION_WORDS * 4)
		return -EINVAL;
	rule = nla_data(info->attrs[AIROHA_QOS_A_TCAM_WORDS]);
	act = nla_data(info->attrs[AIROHA_QOS_A_ACTION_WORDS]);

	mutex_lock(&ifc->lock);
	if (test_bit(slot, ifc->user_used)) {
		ret = -EBUSY;
	} else {
		set_bit(slot, ifc->user_used);
		ret = ifc_rule_write(ifc, slot, rule, act);
		if (ret)
			clear_bit(slot, ifc->user_used);
	}
	mutex_unlock(&ifc->lock);
	if (ret)
		return ret;
	ack.slot = slot;
	return qos_reply_attrs(info, qos_fill_slot, &ack);
}

static int qos_del_ifc_rule_doit(struct sk_buff *skb, struct genl_info *info)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	struct qos_ack_slot ack;
	u32 slot;
	int ret;

	if (!ifc)
		return -ENODEV;
	if (!info->attrs[AIROHA_QOS_A_SLOT])
		return -EINVAL;
	slot = nla_get_u32(info->attrs[AIROHA_QOS_A_SLOT]);
	if (slot < IFC_FIRST_USER_SLOT || slot >= IFC_SLOTS)
		return -EPERM;

	mutex_lock(&ifc->lock);
	ret = ifc_rule_clear(ifc, slot);
	if (!ret)
		ifc_user_slot_free(ifc, slot);
	mutex_unlock(&ifc->lock);
	if (ret)
		return ret;
	ack.slot = slot;
	return qos_reply_attrs(info, qos_fill_slot, &ack);
}

/* ---- UDF extractors --------------------------------------------------- */

struct qos_ack_udf {
	u32 index;
	u32 offset;
};

static int qos_fill_udf(struct sk_buff *skb, void *arg)
{
	struct qos_ack_udf *a = arg;

	return nla_put_u32(skb, AIROHA_QOS_A_UDF_INDEX, a->index) ||
	       nla_put_u32(skb, AIROHA_QOS_A_UDF_OFFSET, a->offset);
}

static int qos_set_udf_doit(struct sk_buff *skb, struct genl_info *info)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	struct qos_ack_udf ack;
	u32 idx, raw_off, off, len, mask = 0xffff;
	u8 base = 0;
	void __iomem *reg;
	u32 val;

	if (!ifc)
		return -ENODEV;
	if (!info->attrs[AIROHA_QOS_A_UDF_INDEX] ||
	    !info->attrs[AIROHA_QOS_A_UDF_OFFSET])
		return -EINVAL;
	idx = nla_get_u32(info->attrs[AIROHA_QOS_A_UDF_INDEX]);
	raw_off = nla_get_u32(info->attrs[AIROHA_QOS_A_UDF_OFFSET]);
	if (idx >= AIROHA_NL_UDF_COUNT)
		return -EINVAL;
	if (info->attrs[AIROHA_QOS_A_UDF_LENGTH])
		len = nla_get_u32(info->attrs[AIROHA_QOS_A_UDF_LENGTH]);
	else
		len = 2;
	if (len < 1 || len > 4)
		return -EINVAL;
	if (info->attrs[AIROHA_QOS_A_UDF_MASK])
		mask = nla_get_u32(info->attrs[AIROHA_QOS_A_UDF_MASK]);
	if (raw_off > 0xffffU)
		return -EINVAL;
	/*
	 * Upper bits [15:14] optionally select extraction base:
	 *   0 = L2 (backward-compatible default for plain offsets <= 0x3fff)
	 *   1 = L3 (IP header)
	 *   2 = L4 (TCP/UDP payload)
	 */
	base = (u8)((raw_off >> 14) & 0x3U);
	if (base == 3U)
		return -EINVAL;
	off = raw_off & 0x3fffU;

	mutex_lock(&ifc->lock);
	reg = ifc->fe + AIROHA_FE_IFC_UDF_PAIR_REG(idx);
	val = ioread32(reg);
	val &= ~(AIROHA_FE_IFC_UDF_BASE_MASK(idx) |
		 AIROHA_FE_IFC_UDF_OFFSET_MASK(idx));
	val |= ((u32)base << AIROHA_FE_IFC_UDF_BASE_SHIFT(idx)) &
	       AIROHA_FE_IFC_UDF_BASE_MASK(idx);
	val |= (off << AIROHA_FE_IFC_UDF_OFFSET_SHIFT(idx)) &
	       AIROHA_FE_IFC_UDF_OFFSET_MASK(idx);
	iowrite32(val, reg);

	/* Program corresponding LUT1 UDF mask subtable entry (subtable 6). */
	if (mask != 0xffffU) {
		u32 lut1_data[4] = { mask & 0xffffU, (u32)base, off, 0 };

		ifc_table_rw(ifc, AIROHA_IFC_SEL_LUT1, AIROHA_IFC_CMD_WRITE,
			     (u16)(96U + idx), 0, lut1_data);
	}

	ifc->udf[idx].configured = true;
	ifc->udf[idx].base = base;
	ifc->udf[idx].offset = off;
	ifc->udf[idx].length = len;
	ifc->udf[idx].mask = mask;
	mutex_unlock(&ifc->lock);

	ack.index = idx;
	ack.offset = raw_off;
	return qos_reply_attrs(info, qos_fill_udf, &ack);
}

/* ---- first-packet DPI marking ---------------------------------------- */

static const struct ifc_dpi_sig *ifc_dpi_lookup(const char *name)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(ifc_dpi_sigs); i++)
		if (!strcmp(ifc_dpi_sigs[i].name, name))
			return &ifc_dpi_sigs[i];
	return NULL;
}

static void ifc_dpi_build(const struct ifc_dpi_sig *sig, u8 dscp, u8 mib_id,
			  u32 rule[AIROHA_IFC_RULE_WORDS],
			  u32 act[AIROHA_IFC_ACTION_WORDS])
{
	memset(rule, 0, AIROHA_IFC_RULE_WORDS * sizeof(u32));
	memset(act, 0, AIROHA_IFC_ACTION_WORDS * sizeof(u32));

	/* IPv4 TCP/UDP destination-port classification */
	rule[0] = (IFC_RULE_TYPE1 << IFC_R0_RULE_TYPE_SHIFT) | IFC_R0_IPV4_VLD;
	rule[1] = ((u32)sig->l4_proto << IFC_T1_W1_L4_PROTO_SHIFT) |
		  IFC_T1_W1_L4_PROTO_VLD | IFC_T1_W1_L4_PORT_VLD;
	rule[2] = (u32)sig->dport << IFC_T1_W2_DPORT_SHIFT;

	/* Mark DSCP + DPI flag and increment dedicated 5-bit MIB (8..23)
	 * without overflowing IFC_ACT_W0_MIB_ID when TCAM slot >= 32.
	 */
	act[0] = IFC_ACT_W0_RULE_EN | IFC_ACT_W0_RULE_END |
		 IFC_ACT_W0_MIB_EN |
		 ((u32)(mib_id & 0x1FU) << IFC_ACT_W0_MIB_ID_SHIFT);
	act[1] = IFC_ACT_EN_H_DSCP | IFC_ACT_EN_H_DPI;
	act[2] = IFC_ACT_W2_DPI;
	act[3] = (u32)dscp << IFC_ACT_W3_DSCP_SHIFT;
	act[4] = 0;
}

static int qos_add_dpi_rule_doit(struct sk_buff *skb, struct genl_info *info)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	const struct ifc_dpi_sig *sig;
	const char *name;
	struct ifc_dpi_rule *rule = NULL;
	u32 dscp, rate = 0, slot;
	u32 rw[AIROHA_IFC_RULE_WORDS], aw[AIROHA_IFC_ACTION_WORDS];
	struct qos_ack_slot ack;
	unsigned int i;
	int ret;

	if (!ifc)
		return -ENODEV;
	if (!info->attrs[AIROHA_QOS_A_APP_NAME] ||
	    !info->attrs[AIROHA_QOS_A_DSCP])
		return -EINVAL;
	name = nla_data(info->attrs[AIROHA_QOS_A_APP_NAME]);
	dscp = nla_get_u32(info->attrs[AIROHA_QOS_A_DSCP]);
	if (dscp > 63)
		return -EINVAL;
	if (info->attrs[AIROHA_QOS_A_RATE_KBPS])
		rate = nla_get_u32(info->attrs[AIROHA_QOS_A_RATE_KBPS]);
	sig = ifc_dpi_lookup(name);
	if (!sig)
		return -ENOENT;

	mutex_lock(&ifc->lock);
	for (i = 0; i < IFC_MAX_DPI_RULES; i++) {
		if (ifc->dpi[i].used && !strcmp(ifc->dpi[i].name, name)) {
			rule = &ifc->dpi[i];
			break;
		}
		if (!ifc->dpi[i].used && !rule)
			rule = &ifc->dpi[i];
	}
	if (!rule) {
		mutex_unlock(&ifc->lock);
		return -ENOSPC;
	}
	if (rule->used) {
		/* replacing an existing app rule: release its old hardware slot */
		ret = ifc_rule_clear(ifc, rule->slot);
		if (!ret)
			ifc_user_slot_free(ifc, rule->slot);
		if (ret) {
			mutex_unlock(&ifc->lock);
			return ret;
		}
		memset(rule, 0, sizeof(*rule));
	}
	ret = ifc_user_slot_alloc(ifc, &slot);
	if (ret) {
		mutex_unlock(&ifc->lock);
		return ret;
	}
	{
		u8 mib_id = (u8)((IFC_VIP_SLOTS + (unsigned int)(rule - ifc->dpi)) & 0x1FU);

		ifc_dpi_build(sig, dscp, mib_id, rw, aw);
		ret = ifc_rule_write(ifc, slot, rw, aw);
		if (ret) {
			ifc_user_slot_free(ifc, slot);
			mutex_unlock(&ifc->lock);
			return ret;
		}
		memset(rule, 0, sizeof(*rule));
		rule->used = true;
		strscpy(rule->name, name, sizeof(rule->name));
		rule->dscp = dscp;
		rule->rate_kbps = rate;
		rule->slot = slot;
		rule->mib_id = mib_id;
	}
	mutex_unlock(&ifc->lock);

	ack.slot = slot;
	return qos_reply_attrs(info, qos_fill_slot, &ack);
}

struct qos_ack_dpi {
	const char *name;
	u32 dscp;
};

static int qos_fill_dpi(struct sk_buff *skb, void *arg)
{
	struct qos_ack_dpi *a = arg;

	return nla_put_string(skb, AIROHA_QOS_A_APP_NAME, a->name) ||
	       nla_put_u32(skb, AIROHA_QOS_A_DSCP, a->dscp);
}

static int qos_del_dpi_rule_doit(struct sk_buff *skb, struct genl_info *info)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	struct qos_ack_dpi ack;
	const char *name;
	unsigned int i;
	int ret = -ENOENT;

	if (!ifc)
		return -ENODEV;
	if (!info->attrs[AIROHA_QOS_A_APP_NAME])
		return -EINVAL;
	name = nla_data(info->attrs[AIROHA_QOS_A_APP_NAME]);

	mutex_lock(&ifc->lock);
	for (i = 0; i < IFC_MAX_DPI_RULES; i++) {
		struct ifc_dpi_rule *r = &ifc->dpi[i];

		if (!r->used || strcmp(r->name, name))
			continue;
		ret = ifc_rule_clear(ifc, r->slot);
		if (!ret) {
			ifc_user_slot_free(ifc, r->slot);
			memset(r, 0, sizeof(*r));
		}
		break;
	}
	mutex_unlock(&ifc->lock);
	if (ret)
		return ret;
	ack.name = name;
	ack.dscp = 0;
	return qos_reply_attrs(info, qos_fill_dpi, &ack);
}

static int ifc_dpi_fill(struct sk_buff *skb, void *arg,
			struct netlink_callback *cb, int idx)
{
	struct ifc_dpi_rule *r = arg;
	u32 active = r->used;
	u64 hits = 0;
	u64 bytes = 0;

	if (r->used) {
		struct airoha_ifc *ifc = READ_ONCE(g_ifc);

		if (ifc)
			ifc_read_mib(ifc, r->mib_id, &hits, &bytes);
	}
	return nla_put_string(skb, AIROHA_QOS_A_APP_NAME, r->name) ||
	       nla_put_u32(skb, AIROHA_QOS_A_DSCP, r->dscp) ||
	       nla_put_u32(skb, AIROHA_QOS_A_RATE_KBPS, r->rate_kbps) ||
	       nla_put_u8(skb, AIROHA_QOS_A_ACTIVE, active) ||
	       nla_put_u64_64bit(skb, AIROHA_QOS_A_HITS, hits,
				 AIROHA_QOS_A_UNSPEC);
}

static int qos_get_dpi_rules_dumpit(struct sk_buff *skb,
				    struct netlink_callback *cb)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	unsigned int i = cb->args[0];

	if (!ifc)
		return -ENODEV;
	for (; i < IFC_MAX_DPI_RULES; i++) {
		struct ifc_dpi_rule snap;
		void *hdr;

		mutex_lock(&ifc->lock);
		snap = ifc->dpi[i];
		mutex_unlock(&ifc->lock);
		if (!snap.used)
			continue;
		hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid,
				  cb->nlh->nlmsg_seq, &airoha_qos_genl_family,
				  NLM_F_MULTI, AIROHA_QOS_CMD_GET_DPI_RULES);
		if (!hdr)
			break;
		if (ifc_dpi_fill(skb, &snap, cb, i)) {
			genlmsg_cancel(skb, hdr);
			break;
		}
		genlmsg_end(skb, hdr);
	}
	cb->args[0] = i;
	return skb->len;
}

/* ---- IFC counters ----------------------------------------------------- */

static int qos_get_ifc_counters_dumpit(struct sk_buff *skb,
				       struct netlink_callback *cb)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	unsigned int idx = cb->args[0];
	int ret;

	if (!ifc)
		return -ENODEV;

	for (; idx < AIROHA_NL_IFC_SLOTS; idx++) {
		u64 packets, bytes;
		void *hdr;

		ret = ifc_read_mib(ifc, idx, &packets, &bytes);
		if (ret)
			break;
		hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid,
				  cb->nlh->nlmsg_seq, &airoha_qos_genl_family,
				  NLM_F_MULTI,
				  AIROHA_QOS_CMD_GET_IFC_COUNTERS);
		if (!hdr)
			break;
		if (nla_put_u32(skb, AIROHA_QOS_A_SLOT, idx) ||
		    nla_put_u64_64bit(skb, AIROHA_QOS_A_PACKETS, packets,
				       AIROHA_QOS_A_UNSPEC) ||
		    nla_put_u64_64bit(skb, AIROHA_QOS_A_BYTES, bytes,
				       AIROHA_QOS_A_UNSPEC)) {
			genlmsg_cancel(skb, hdr);
			break;
		}
		genlmsg_end(skb, hdr);
	}
	cb->args[0] = idx;
	return skb->len;
}

/* ---- QDMA WRR weights ------------------------------------------------- */

struct qos_ack_wrr {
	u32 channel;
	u32 queue;
	u32 weight;
};

static int qos_fill_wrr(struct sk_buff *skb, void *arg)
{
	struct qos_ack_wrr *a = arg;

	return nla_put_u32(skb, AIROHA_QOS_A_CHANNEL, a->channel) ||
	       nla_put_u32(skb, AIROHA_QOS_A_QUEUE, a->queue) ||
	       nla_put_u32(skb, AIROHA_QOS_A_WEIGHT, a->weight);
}

static int qos_set_wrr_doit(struct sk_buff *skb, struct genl_info *info)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	struct qos_ack_wrr ack;
	void __iomem *reg;
	u32 ch, q, w, val;
	void __iomem *mode_reg;
	int ret;

	if (!ifc)
		return -ENODEV;
	if (!info->attrs[AIROHA_QOS_A_CHANNEL] ||
	    !info->attrs[AIROHA_QOS_A_QUEUE] ||
	    !info->attrs[AIROHA_QOS_A_WEIGHT])
		return -EINVAL;
	ch = nla_get_u32(info->attrs[AIROHA_QOS_A_CHANNEL]);
	q = nla_get_u32(info->attrs[AIROHA_QOS_A_QUEUE]);
	w = nla_get_u32(info->attrs[AIROHA_QOS_A_WEIGHT]);
	if (ch >= AIROHA_NL_QDMA_CHANNELS || q >= AIROHA_NL_QDMA_QUEUES_PER_CHANNEL)
		return -EINVAL;
	if (w > 0xffff)
		return -EINVAL;

	mutex_lock(&ifc->lock);
	reg = ifc->qdma1 + AIROHA_QDMA_TXWRR_WEIGHT_CFG;
	val = AIROHA_QDMA_TXWRR_RWCMD |
	      ((w & IFC_QDMA_WRR_VALUE_MASK) << IFC_QDMA_WRR_VALUE_SHIFT) |
	      ((q & 0x7U) << IFC_QDMA_WRR_QUEUE_SHIFT) |
	      ((ch & 0x1FU) << IFC_QDMA_WRR_CHNL_SHIFT);
	iowrite32(val, reg);
	ret = readl_poll_timeout(reg, val, val & IFC_QDMA_WRR_DONE, 10, 1000);
	if (ret) {
		mutex_unlock(&ifc->lock);
		return -ETIMEDOUT;
	}
	/* select WRR8 scheduling for this channel */
	mode_reg = ifc->qdma1 + AIROHA_QDMA_PERCHNL_QOS_MODE(ch >> 3);
	val = ioread32(mode_reg);
	val &= ~AIROHA_QDMA_TXQOS_MODE_MASK(ch & 7);
	val |= AIROHA_QDMA_TXQOS_MODE_VAL(ch & 7, IFC_QDMA_TXQOS_MODE_WRR8);
	iowrite32(val, mode_reg);
	mutex_unlock(&ifc->lock);

	ack.channel = ch;
	ack.queue = q;
	ack.weight = w;
	return qos_reply_attrs(info, qos_fill_wrr, &ack);
}

/* ---- PPE overview (data provided by kmod-airoha-ppe-ext) -------------- */

struct qos_ppe_ack {
	struct airoha_ppe_overview ov;
};

static int qos_fill_ppe(struct sk_buff *skb, void *arg)
{
	struct qos_ppe_ack *a = arg;

	return nla_put_u32(skb, AIROHA_QOS_A_PPE_ENTRIES, a->ov.entries) ||
	       nla_put_u32(skb, AIROHA_QOS_A_PPE_SRAM, a->ov.sram_used) ||
	       nla_put_u32(skb, AIROHA_QOS_A_PPE_DRAM, a->ov.dram_used) ||
	       nla_put_u32(skb, AIROHA_QOS_A_PPE_UNBIND_AGE, a->ov.unbind_age) ||
	       nla_put_u8(skb, AIROHA_QOS_A_PPE2_PRESENT, a->ov.ppe2_present);
}

static int qos_get_ppe_overview_doit(struct sk_buff *skb,
				     struct genl_info *info)
{
	struct qos_ppe_ack ack;
	int (*fn)(struct airoha_ppe_overview *);
	int ret;

	fn = symbol_get(airoha_ppe_overview_get);
	if (!fn)
		return -ENODEV;
	memset(&ack, 0, sizeof(ack));
	ret = fn(&ack.ov);
	symbol_put(airoha_ppe_overview_get);
	if (ret)
		return ret;
	return qos_reply_attrs(info, qos_fill_ppe, &ack);
}

struct qos_ack_queue_stats {
	u32 channel;
	u32 queue;
	u64 packets;
	u64 bytes;
	u8 active;
};

static int qos_fill_queue_stats(struct sk_buff *skb, void *arg)
{
	struct qos_ack_queue_stats *a = arg;

	return nla_put_u32(skb, AIROHA_QOS_A_CHANNEL, a->channel) ||
	       nla_put_u32(skb, AIROHA_QOS_A_QUEUE, a->queue) ||
	       nla_put_u64_64bit(skb, AIROHA_QOS_A_PACKETS, a->packets,
				 AIROHA_QOS_A_UNSPEC) ||
	       nla_put_u64_64bit(skb, AIROHA_QOS_A_BYTES, a->bytes,
				 AIROHA_QOS_A_UNSPEC) ||
	       nla_put_u8(skb, AIROHA_QOS_A_ACTIVE, a->active);
}

static int ifc_read_cntmem_64(void __iomem *qdma, u8 type, u32 ch, u32 q,
			      u64 *out_val)
{
	u32 cmd = ((u32)(type & 0x7U) << AIROHA_QDMA_DBG_CNTMEM_TYPE_SHIFT) |
		  ((ch & 0x1fU) << AIROHA_QDMA_DBG_CNTMEM_CHNL_SHIFT) |
		  ((q & 0x7U) << AIROHA_QDMA_DBG_CNTMEM_QUEUE_SHIFT);
	u32 poll, lo, hi;
	int ret;

	iowrite32(cmd, qdma + AIROHA_QDMA_DBG_CNTMEM_CFG);
	ret = readl_poll_timeout(qdma + AIROHA_QDMA_DBG_CNTMEM_CFG,
				 poll, poll & AIROHA_QDMA_DBG_CNTMEM_DONE,
				 5, 1000);
	if (ret)
		return -ETIMEDOUT;
	lo = ioread32(qdma + AIROHA_QDMA_DBG_CNTMEM_DATA_LO);
	hi = ioread32(qdma + AIROHA_QDMA_DBG_CNTMEM_DATA_HI);
	if (lo == 0xdeadbeefU && hi == 0xdeadbeefU) {
		*out_val = 0;
		return 0;
	}
	*out_val = ((u64)hi << 32) | lo;
	return 0;
}

static u32 ifc_read_chnl_datarate(void __iomem *qdma, u32 ch)
{
	u32 reg = ioread32(qdma + AIROHA_QDMA_PERCHNL_DATARATE(ch >> 1));

	return (ch & 1U) ? ((reg >> 16) & 0xffffU) : (reg & 0xffffU);
}

static void ifc_read_queue_hw_stats(struct airoha_ifc *ifc, u32 ch, u32 q,
				    struct qos_ack_queue_stats *out)
{
	void __iomem *qdma = ifc->qdma1;
	u32 hw_ch = ch;
	u32 close_val;
	u64 ftx_cnt = 0, ctx_cnt = 0;

	lockdep_assert_held(&ifc->lock);

	if (ch >= AIROHA_NL_QDMA_CHANNELS && ifc->qdma0) {
		qdma = ifc->qdma0;
		hw_ch = ch - AIROHA_NL_QDMA_CHANNELS;
	}

	out->channel = ch;
	out->queue = q;
	close_val = ioread32(qdma + AIROHA_QDMA_QUEUE_CLOSE_REG(hw_ch));
	out->active = (close_val & AIROHA_QDMA_QUEUE_CLOSE_Q(q, hw_ch)) ? 0 : 1;

	/*
	 * Query AN7581 QDMA indirect DBG_CNTMEM (0x0600..0x0608) covering all
	 * 32 channels x 8 queues (type 0 = CTX, type 1 = FTX), plus real-time
	 * PERCHNL_DATARATE (0x1200..0x123c) for byte-rate telemetry.
	 */
	if (ifc_read_cntmem_64(qdma, 1 /* FTX */, hw_ch, q, &ftx_cnt) == 0 &&
	    ifc_read_cntmem_64(qdma, 0 /* CTX */, hw_ch, q, &ctx_cnt) == 0) {
		out->packets = ftx_cnt + ctx_cnt;
		out->bytes = (u64)ifc_read_chnl_datarate(qdma, hw_ch) * 125ULL;
		return;
	}

	/* Fallback to DBG_CNTR slots 8..31 for channels 0..2 if CNTMEM absent. */
	if (hw_ch < 3U) {
		u32 slot = 8U + (hw_ch * 8U) + (q & 0x7U);
		u32 cfg = AIROHA_QDMA_DBG_CNTR_EN |
			  (AIROHA_QDMA_DBG_CNTR_SRC_FWD_TX << AIROHA_QDMA_DBG_CNTR_SRC_SHIFT) |
			  AIROHA_QDMA_DBG_CNTR_ALL_RING |
			  ((hw_ch & 0x1fU) << AIROHA_QDMA_DBG_CNTR_CHNL_SHIFT) |
			  ((q & 0x7U) << AIROHA_QDMA_DBG_CNTR_QUEUE_SHIFT);
		u32 pkts;

		if (ioread32(qdma + AIROHA_QDMA_DBG_CNTR_CFG(slot)) != cfg) {
			iowrite32(0, qdma + AIROHA_QDMA_DBG_CNTR_VAL(slot));
			wmb();
			iowrite32(cfg, qdma + AIROHA_QDMA_DBG_CNTR_CFG(slot));
			wmb();
		}
		pkts = ioread32(qdma + AIROHA_QDMA_DBG_CNTR_VAL(slot));
		out->packets = (pkts == 0xdeadbeefU) ? 0 : pkts;
	} else {
		out->packets = 0;
	}
	out->bytes = 0;
}

static int qos_get_queue_stats_doit(struct sk_buff *skb, struct genl_info *info)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	struct qos_ack_queue_stats st;
	u32 ch = 0, q = 0;

	if (!ifc)
		return -ENODEV;
	if (info->attrs[AIROHA_QOS_A_CHANNEL])
		ch = nla_get_u32(info->attrs[AIROHA_QOS_A_CHANNEL]);
	if (info->attrs[AIROHA_QOS_A_QUEUE])
		q = nla_get_u32(info->attrs[AIROHA_QOS_A_QUEUE]);
	if (ch >= AIROHA_NL_QDMA_CHANNELS || q >= AIROHA_NL_QDMA_QUEUES_PER_CHANNEL)
		return -EINVAL;

	mutex_lock(&ifc->lock);
	ifc_read_queue_hw_stats(ifc, ch, q, &st);
	mutex_unlock(&ifc->lock);
	return qos_reply_attrs(info, qos_fill_queue_stats, &st);
}

static int qos_get_queue_stats_dumpit(struct sk_buff *skb,
				      struct netlink_callback *cb)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	u32 idx = cb->args[0], total;

	if (!ifc)
		return -ENODEV;
	total = AIROHA_NL_QDMA_CHANNELS * AIROHA_NL_QDMA_QUEUES_PER_CHANNEL;
	for (; idx < total; idx++) {
		u32 ch = idx / AIROHA_NL_QDMA_QUEUES_PER_CHANNEL;
		u32 q = idx % AIROHA_NL_QDMA_QUEUES_PER_CHANNEL;
		struct qos_ack_queue_stats st;
		void *hdr;

		hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid,
				  cb->nlh->nlmsg_seq, &airoha_qos_genl_family,
				  NLM_F_MULTI, AIROHA_QOS_CMD_GET_QUEUE_STATS);
		if (!hdr)
			break;
		mutex_lock(&ifc->lock);
		ifc_read_queue_hw_stats(ifc, ch, q, &st);
		mutex_unlock(&ifc->lock);
		if (qos_fill_queue_stats(skb, &st)) {
			genlmsg_cancel(skb, hdr);
			break;
		}
		genlmsg_end(skb, hdr);
	}
	cb->args[0] = idx;
	return skb->len;
}

/*
 * TRTCM indirect register access with AN7581 silicon read-back verify retry
 * loop (compensates hardware token-bucket refresh write collision erratum).
 */
static int trtcm_reg_rw_once(void __iomem *qdma, u32 param_off, u32 data_off,
			     u32 idx_word, u8 type, u8 rate_type,
			     bool write, u32 *val)
{
	u32 idx = idx_word & 0x7fU;
	u32 grp = (idx_word >> 8) & 0x3U;
	u32 cmd = (write ? AIROHA_QDMA_TRTCM_PARA_RWCMD : 0) |
		  ((u32)(type & 0x3U) << AIROHA_QDMA_TRTCM_PARA_TYPE_SHIFT) |
		  (grp << AIROHA_QDMA_TRTCM_PARA_GRP_SHIFT) |
		  (idx << AIROHA_QDMA_TRTCM_PARA_IDX_SHIFT) |
		  ((u32)(rate_type & 0x1U) << AIROHA_QDMA_TRTCM_PARA_RATE_SHIFT);
	u32 poll;
	int ret;

	if (write)
		iowrite32(*val, qdma + data_off);
	iowrite32(cmd, qdma + param_off);
	ret = readl_poll_timeout(qdma + param_off,
				 poll, poll & AIROHA_QDMA_TRTCM_PARA_DONE,
				 10, 10000);
	if (!ret && !write)
		*val = ioread32(qdma + data_off);
	return ret ? -ETIMEDOUT : 0;
}

static int trtcm_param_rw_bank(void __iomem *qdma, u32 param_off, u32 data_off,
			       u32 idx_word, u8 type, u8 rate_type,
			       bool write, u32 *val)
{
	int ret, attempt;

	if (!write)
		return trtcm_reg_rw_once(qdma, param_off, data_off,
					 idx_word, type, rate_type, false, val);

	for (attempt = 0; attempt < 5; attempt++) {
		u32 verify = 0;

		ret = trtcm_reg_rw_once(qdma, param_off, data_off,
					idx_word, type, rate_type, true, val);
		if (ret)
			return ret;
		ret = trtcm_reg_rw_once(qdma, param_off, data_off,
					idx_word, type, rate_type, false, &verify);
		if (ret)
			return ret;
		if (verify == *val)
			return 0;
	}
	return 0;
}

static int trtcm_program_rate(void __iomem *qdma, u32 cfg_off, u32 param_off,
			      u32 data_off, u32 idx_word, u32 kbps)
{
	u32 cfg, tick, unit, rate_int, rate_frac, rate_reg;
	u32 bucket_shift = 16U; /* 64 KiB burst */
	u32 mode;
	int ret;

	cfg = ioread32(qdma + cfg_off);
	if (!(cfg & AIROHA_QDMA_TRTCM_FAST_TICK_MASK))
		cfg = AIROHA_QDMA_TRTCM_EN |
		      (40U << AIROHA_QDMA_TRTCM_SLOW_RATIO_SHIFT) | 25U;
	else
		cfg |= AIROHA_QDMA_TRTCM_EN;
	iowrite32(cfg, qdma + cfg_off);

	tick = cfg & AIROHA_QDMA_TRTCM_FAST_TICK_MASK;
	unit = 8000U / (tick ? tick : 25U);
	if (!unit)
		unit = 1U;

	rate_int = kbps / unit;
	rate_frac = ((kbps % unit) << AIROHA_QDMA_TRTCM_TOKEN_INT_SHIFT) / unit;
	rate_reg = ((rate_int << AIROHA_QDMA_TRTCM_TOKEN_INT_SHIFT) &
		    AIROHA_QDMA_TRTCM_TOKEN_INT_MASK) |
		   (rate_frac & AIROHA_QDMA_TRTCM_TOKEN_FRAC_MASK);

	for (mode = 0; mode <= 1; mode++) {
		u32 misc = 0;

		ret = trtcm_param_rw_bank(qdma, param_off, data_off, idx_word,
					  0 /* MISC */, mode, false, &misc);
		if (ret)
			return ret;
		if (kbps)
			misc |= AIROHA_QDMA_TRTCM_MISC_METER_EN;
		else
			misc &= ~AIROHA_QDMA_TRTCM_MISC_METER_EN;
		misc &= ~(AIROHA_QDMA_TRTCM_MISC_TICK_SEL |
			  AIROHA_QDMA_TRTCM_MISC_PKT_MODE);
		ret = trtcm_param_rw_bank(qdma, param_off, data_off, idx_word,
					  0 /* MISC */, mode, true, &misc);
		if (ret)
			return ret;
		ret = trtcm_param_rw_bank(qdma, param_off, data_off, idx_word,
					  1 /* RATE */, mode, true, &rate_reg);
		if (ret)
			return ret;
		ret = trtcm_param_rw_bank(qdma, param_off, data_off, idx_word,
					  2 /* BUCKET */, mode, true, &bucket_shift);
		if (ret)
			return ret;
	}
	return 0;
}

static int ifc_sla_alloc_slot(struct airoha_ifc *ifc, int qdma_idx, u32 hw_ch)
{
	void __iomem *qdma = qdma_idx ? ifc->qdma1 : ifc->qdma0;
	int i, free_slot = -1;
	u32 sel;

	for (i = 0; i < AIROHA_QDMA_SLA_MAX_CHNLS; i++) {
		if (ifc->sla_ch[qdma_idx][i] == (s8)hw_ch)
			return i;
		if (ifc->sla_ch[qdma_idx][i] < 0 && free_slot < 0)
			free_slot = i;
	}
	if (free_slot < 0)
		return -ENOSPC;

	ifc->sla_ch[qdma_idx][free_slot] = (s8)hw_ch;
	sel = ioread32(qdma + AIROHA_QDMA_SLA_CHNL_SEL);
	sel &= ~(0xffU << (free_slot * 8));
	sel |= (hw_ch & 0x1fU) << (free_slot * 8);
	iowrite32(sel, qdma + AIROHA_QDMA_SLA_CHNL_SEL);
	return free_slot;
}

struct qos_ack_shaper {
	u32 channel;
	u32 queue;
	u64 bps;
};

static int qos_fill_shaper(struct sk_buff *skb, void *arg)
{
	struct qos_ack_shaper *a = arg;

	return nla_put_u32(skb, AIROHA_QOS_A_CHANNEL, a->channel) ||
	       nla_put_u32(skb, AIROHA_QOS_A_QUEUE, a->queue) ||
	       nla_put_u64_64bit(skb, AIROHA_QOS_A_SHAPER_BPS, a->bps,
				 AIROHA_QOS_A_UNSPEC);
}

static int qos_set_shaper_doit(struct sk_buff *skb, struct genl_info *info)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	struct qos_ack_shaper ack;
	void __iomem *qdma;
	bool has_queue = false;
	u32 ch, hw_ch, q = 0, kbps;
	int qdma_idx, ret;
	u64 bps;

	if (!ifc)
		return -ENODEV;
	if (!info->attrs[AIROHA_QOS_A_CHANNEL] ||
	    !info->attrs[AIROHA_QOS_A_SHAPER_BPS])
		return -EINVAL;
	ch = nla_get_u32(info->attrs[AIROHA_QOS_A_CHANNEL]);
	if (info->attrs[AIROHA_QOS_A_QUEUE]) {
		q = nla_get_u32(info->attrs[AIROHA_QOS_A_QUEUE]);
		has_queue = true;
	}
	/* Channels 0..31 target QDMA1 (WAN); 32..63 target QDMA0 (LAN). */
	if (ch >= (2U * AIROHA_NL_QDMA_CHANNELS) ||
	    q >= AIROHA_NL_QDMA_QUEUES_PER_CHANNEL)
		return -EINVAL;

	if (ch >= AIROHA_NL_QDMA_CHANNELS) {
		if (!ifc->qdma0)
			return -ENODEV;
		qdma = ifc->qdma0;
		qdma_idx = 0;
		hw_ch = ch - AIROHA_NL_QDMA_CHANNELS;
	} else {
		qdma = ifc->qdma1;
		qdma_idx = 1;
		hw_ch = ch;
	}

	bps = nla_get_u64(info->attrs[AIROHA_QOS_A_SHAPER_BPS]);
	kbps = (u32)min_t(u64, div_u64(bps, 1000U), 10000000U);

	mutex_lock(&ifc->lock);
	if (has_queue) {
		int sla = ifc_sla_alloc_slot(ifc, qdma_idx, hw_ch);

		if (sla < 0) {
			ret = sla;
			goto out_unlock;
		}
		ret = trtcm_program_rate(qdma,
					 AIROHA_QDMA_SLA_TRTCM_CFG,
					 AIROHA_QDMA_SLA_TRTCM_PARAM,
					 AIROHA_QDMA_SLA_TRTCM_DATA_LO,
					 (u32)(sla * 8 + q), kbps);
		if (!ret)
			ifc->sla_bps[qdma_idx][sla][q] = bps;
	} else {
		ret = trtcm_program_rate(qdma,
					 AIROHA_QDMA_EGRESS_TRTCM_CFG,
					 AIROHA_QDMA_EGRESS_TRTCM_PARAM,
					 AIROHA_QDMA_EGRESS_TRTCM_DATA_LO,
					 hw_ch, kbps);
		if (!ret) {
			if (qdma_idx)
				ifc->shaper_bps[hw_ch] = bps;
			else
				ifc->shaper_bps_lan[hw_ch] = bps;
		}
	}
out_unlock:
	mutex_unlock(&ifc->lock);
	if (ret)
		return ret;
	ack.channel = ch;
	ack.queue = q;
	ack.bps = bps;
	return qos_reply_attrs(info, qos_fill_shaper, &ack);
}

static const struct genl_ops airoha_qos_genl_ops[] = {
	{
		.cmd = AIROHA_QOS_CMD_GET_IFC_COUNTERS,
		.flags = GENL_ADMIN_PERM,
		.dumpit = qos_get_ifc_counters_dumpit,
	},
	{
		.cmd = AIROHA_QOS_CMD_GET_QUEUE_STATS,
		.flags = GENL_ADMIN_PERM,
		.doit = qos_get_queue_stats_doit,
		.dumpit = qos_get_queue_stats_dumpit,
	},
	{
		.cmd = AIROHA_QOS_CMD_ADD_IFC_RULE,
		.flags = GENL_ADMIN_PERM,
		.doit = qos_add_ifc_rule_doit,
	},
	{
		.cmd = AIROHA_QOS_CMD_DEL_IFC_RULE,
		.flags = GENL_ADMIN_PERM,
		.doit = qos_del_ifc_rule_doit,
	},
	{
		.cmd = AIROHA_QOS_CMD_SET_UDF,
		.flags = GENL_ADMIN_PERM,
		.doit = qos_set_udf_doit,
	},
	{
		.cmd = AIROHA_QOS_CMD_ADD_DPI_RULE,
		.flags = GENL_ADMIN_PERM,
		.doit = qos_add_dpi_rule_doit,
	},
	{
		.cmd = AIROHA_QOS_CMD_DEL_DPI_RULE,
		.flags = GENL_ADMIN_PERM,
		.doit = qos_del_dpi_rule_doit,
	},
	{
		.cmd = AIROHA_QOS_CMD_GET_DPI_RULES,
		.flags = GENL_ADMIN_PERM,
		.dumpit = qos_get_dpi_rules_dumpit,
	},
	{
		.cmd = AIROHA_QOS_CMD_SET_WRR,
		.flags = GENL_ADMIN_PERM,
		.doit = qos_set_wrr_doit,
	},
	{
		.cmd = AIROHA_QOS_CMD_SET_SHAPER,
		.flags = GENL_ADMIN_PERM,
		.doit = qos_set_shaper_doit,
	},
	{
		.cmd = AIROHA_QOS_CMD_GET_PPE_OVERVIEW,
		.flags = GENL_ADMIN_PERM,
		.doit = qos_get_ppe_overview_doit,
	},
};

static struct genl_family airoha_qos_genl_family = {
	.name = AIROHA_NL_QOS_FAMILY,
	.version = AIROHA_NL_VERSION,
	.maxattr = AIROHA_QOS_A_MAX,
	.module = THIS_MODULE,
	.ops = airoha_qos_genl_ops,
	.n_ops = ARRAY_SIZE(airoha_qos_genl_ops),
	.policy = qos_policy,
};

/* ---------------------------------------------------------------------- */
/* SoC telemetry family "airoha_soc"                                       */
/*                                                                          */
/* Read-only chip caps, FE status and PCS link info for airoha-soc-ctl and  */
/* the LuCI rpcd backend.  Hosted here because this tree has no             */
/* kmod-airoha-npu; the FE/QDMA windows are already mapped by this driver   */
/* and the chip family/revision come straight from the SCU registers.       */
/* ---------------------------------------------------------------------- */

static struct genl_family airoha_soc_genl_family;

static u32 soc_canonical_family(u32 raw)
{
	switch (raw) {
	case 0x000eU:
	case 0x7581U:
		return 0x7581U;
	case 0x7583U:
		return 0x7583U;
	case 0x7552U:
		return 0x7552U;
	case 0U:
		return of_machine_is_compatible("airoha,en7583") ? 0x7583U :
		       of_machine_is_compatible("airoha,en7552") ? 0x7552U :
		       0x7581U;
	default:
		return raw;
	}
}

static u32 soc_chip_family(void)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	u32 raw = 0;

	if (ifc && ifc->scu)
		raw = ioread32(ifc->scu + AIROHA_SCU_CHIP_ID_REG) >> 16;
	return soc_canonical_family(raw);
}

static int soc_get_caps_doit(struct sk_buff *skb, struct genl_info *info)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	struct sk_buff *msg;
	void *hdr;
	u32 family, revision, harts;
	u8 has_ppe2, has_fttr;

	family = soc_chip_family();
	revision = 0;
	if (ifc && ifc->scu) {
		u32 variant = ioread32(ifc->scu + AIROHA_SCU_VARIANT_REG);

		revision = ((variant >> 3) & 0x10U) | (variant & 0xFU);
	}
	harts = (family == 0x7583U) ? 6U : (family == 0x7552U) ? 2U : 8U;
	has_ppe2 = family == 0x7581U || harts == 8U;
	has_fttr = of_machine_is_compatible("h3c,hm2004-du") || harts == 6U;

	msg = genlmsg_new(NLMSG_GOODSIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put(msg, info->snd_portid, info->snd_seq,
			  &airoha_soc_genl_family, 0, AIROHA_SOC_CMD_GET_CAPS);
	if (!hdr) {
		nlmsg_free(msg);
		return -ENOMEM;
	}
	if (nla_put_u32(msg, AIROHA_SOC_A_CHIP_FAMILY, family) ||
	    nla_put_u32(msg, AIROHA_SOC_A_CHIP_REVISION, revision) ||
	    nla_put_u32(msg, AIROHA_SOC_A_HART_COUNT, harts) ||
	    nla_put_u8(msg, AIROHA_SOC_A_HAS_PPE2, has_ppe2) ||
	    nla_put_u8(msg, AIROHA_SOC_A_HAS_FTTR_OLT, has_fttr) ||
	    nla_put_u32(msg, AIROHA_SOC_A_DRIVER_ABI, AIROHA_NL_VERSION)) {
		genlmsg_cancel(msg, hdr);
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int soc_get_fe_status_doit(struct sk_buff *skb,
				  struct genl_info *info)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	struct sk_buff *msg;
	void *hdr;
	u32 sta2, sta1, st2, p2, total, rx_ok, rx_drop, q0_free, q1_free;

	if (!ifc)
		return -ENODEV;

	sta2 = ioread32(ifc->fe + PPE_PSE_PORT_Q_USE_STA2_REG);
	sta1 = ioread32(ifc->fe + PPE_PSE_IQ_STA1_REG);
	st2 = ioread32(ifc->fe + PPE_PSE_IQ_STA2_REG);
	p2 = (sta2 >> PPE_PSE_P2_IQ_SHIFT) & PPE_PSE_P2_IQ_MASK;
	total = ((sta1 >> PPE_PSE_IQ_P0_SHIFT) & 0xffU) +
		((sta1 >> PPE_PSE_IQ_P1_SHIFT) & 0xffU) +
		((sta1 >> PPE_PSE_IQ_P2_SHIFT) & 0xffU) +
		((st2 >> PPE_PSE_IQ_P4_SHIFT) & 0xffU) +
		((st2 >> PPE_PSE_IQ_P5_SHIFT) & 0xffU) +
		((st2 >> PPE_PSE_IQ_P6_SHIFT) & 0xffU);
	rx_ok = ioread32(ifc->fe + AIROHA_FE_GDMA2_RX_OKCNT_REG);
	rx_drop = ioread32(ifc->fe + AIROHA_FE_GDMA2_RX_OVDROPCNT_REG);
	q0_free = ioread32(ifc->qdma0 + AIROHA_QDMA_LMGR_FREE_DSCP_CNT) &
		  AIROHA_QDMA_LMGR_FREE_MASK;
	q1_free = ioread32(ifc->qdma1 + AIROHA_QDMA_LMGR_FREE_DSCP_CNT) &
		  AIROHA_QDMA_LMGR_FREE_MASK;

	msg = genlmsg_new(NLMSG_GOODSIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put(msg, info->snd_portid, info->snd_seq,
			  &airoha_soc_genl_family, 0,
			  AIROHA_SOC_CMD_GET_FE_STATUS);
	if (!hdr) {
		nlmsg_free(msg);
		return -ENOMEM;
	}
	if (nla_put_u32(msg, AIROHA_SOC_A_P2_IQ_PCNT, p2) ||
	    nla_put_u32(msg, AIROHA_SOC_A_TOTAL_IQ_PCNT, total) ||
	    nla_put_u32(msg, AIROHA_SOC_A_GDMA2_RX_OK, rx_ok) ||
	    nla_put_u32(msg, AIROHA_SOC_A_GDMA2_RX_DROP, rx_drop) ||
	    nla_put_u32(msg, AIROHA_SOC_A_QDMA0_FREE_DSCP, q0_free) ||
	    nla_put_u32(msg, AIROHA_SOC_A_QDMA1_FREE_DSCP, q1_free)) {
		genlmsg_cancel(msg, hdr);
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int soc_put_pcs_netdev(struct sk_buff *msg, u32 idx,
			      struct net_device *ndev, u32 resets)
{
	struct ethtool_link_ksettings ks;
	u8 link = netif_carrier_ok(ndev) ? 1 : 0;
	u32 speed = 0;
	u8 rate_adapt;

	memset(&ks, 0, sizeof(ks));
	if (ndev->ethtool_ops && ndev->ethtool_ops->get_link_ksettings &&
	    __ethtool_get_link_ksettings(ndev, &ks) == 0 &&
	    ks.base.speed != (u32)SPEED_UNKNOWN)
		speed = ks.base.speed;
	else if (link)
		speed = 1000U;
	rate_adapt = (speed >= 2500U) ? 1 : 0;

	if (nla_put_u32(msg, AIROHA_SOC_A_PCS_PORT, idx) ||
	    nla_put_u8(msg, AIROHA_SOC_A_PCS_LINK, link) ||
	    nla_put_u32(msg, AIROHA_SOC_A_PCS_SPEED_MBPS, speed) ||
	    nla_put_u8(msg, AIROHA_SOC_A_RATE_ADAPTATION, rate_adapt) ||
	    nla_put_u32(msg, AIROHA_SOC_A_GLOBAL_DIGITAL_RESET_COUNT, resets))
		return -EMSGSIZE;
	return 0;
}

static int soc_get_pcs_doit(struct sk_buff *skb, struct genl_info *info)
{
	static const char *const ifnames[] = {
		"eth0", "eth1", "lan1", "lan2", "lan3", "lan4", "wan", "pon0"
	};
	struct sk_buff *msg;
	void *hdr;
	u32 i, count = 0;

	msg = genlmsg_new(NLMSG_GOODSIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put(msg, info->snd_portid, info->snd_seq,
			  &airoha_soc_genl_family, 0, AIROHA_SOC_CMD_GET_PCS);
	if (!hdr) {
		nlmsg_free(msg);
		return -ENOMEM;
	}

	rtnl_lock();
	for (i = 0; i < ARRAY_SIZE(ifnames); i++) {
		struct net_device *ndev = dev_get_by_name(&init_net, ifnames[i]);

		if (!ndev)
			continue;
		if (soc_put_pcs_netdev(msg, i, ndev, 0)) {
			dev_put(ndev);
			rtnl_unlock();
			genlmsg_cancel(msg, hdr);
			nlmsg_free(msg);
			return -EMSGSIZE;
		}
		dev_put(ndev);
		count++;
	}
	rtnl_unlock();

	if (!count) {
		/* Emit placeholder port 0 when netdevs have not registered yet. */
		if (nla_put_u32(msg, AIROHA_SOC_A_PCS_PORT, 0) ||
		    nla_put_u8(msg, AIROHA_SOC_A_PCS_LINK, 0) ||
		    nla_put_u32(msg, AIROHA_SOC_A_PCS_SPEED_MBPS, 0) ||
		    nla_put_u8(msg, AIROHA_SOC_A_RATE_ADAPTATION, 0) ||
		    nla_put_u32(msg, AIROHA_SOC_A_GLOBAL_DIGITAL_RESET_COUNT, 0)) {
			genlmsg_cancel(msg, hdr);
			nlmsg_free(msg);
			return -EMSGSIZE;
		}
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static const struct genl_ops airoha_soc_genl_ops[] = {
	{
		.cmd = AIROHA_SOC_CMD_GET_CAPS,
		.flags = GENL_ADMIN_PERM,
		.doit = soc_get_caps_doit,
	},
	{
		.cmd = AIROHA_SOC_CMD_GET_FE_STATUS,
		.flags = GENL_ADMIN_PERM,
		.doit = soc_get_fe_status_doit,
	},
	{
		.cmd = AIROHA_SOC_CMD_GET_PCS,
		.flags = GENL_ADMIN_PERM,
		.doit = soc_get_pcs_doit,
	},
};

static struct genl_family airoha_soc_genl_family = {
	.name = AIROHA_NL_SOC_FAMILY,
	.version = AIROHA_NL_VERSION,
	.maxattr = AIROHA_SOC_A_MAX,
	.module = THIS_MODULE,
	.ops = airoha_soc_genl_ops,
	.n_ops = ARRAY_SIZE(airoha_soc_genl_ops),
};

/* ---------------------------------------------------------------------- */
/* /proc/net/airoha_qos_stats & /proc/net/airoha_qos_hosts                */
/* ---------------------------------------------------------------------- */

static int ifc_hex_nibble(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static int ifc_parse_mac(const char *str, u8 mac[ETH_ALEN])
{
	unsigned int i;

	if (!str || strlen(str) != 17)
		return -EINVAL;
	for (i = 0; i < ETH_ALEN; i++) {
		int hi = ifc_hex_nibble(str[i * 3]);
		int lo = ifc_hex_nibble(str[i * 3 + 1]);

		if (hi < 0 || lo < 0)
			return -EINVAL;
		if (i < ETH_ALEN - 1 && str[i * 3 + 2] != ':')
			return -EINVAL;
		mac[i] = (u8)((hi << 4) | lo);
	}
	if (!is_valid_ether_addr(mac))
		return -EINVAL;
	return 0;
}

static int qos_stats_show(struct seq_file *m, void *v)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	unsigned int i, hosts_used = 0, dpi_used = 0, shaper_cnt = 0;
	int mib_err = 0;

	if (!ifc)
		return -ENODEV;

	mutex_lock(&ifc->lock);
	for (i = 0; i < IFC_MAX_HOST_RULES; i++) {
		if (ifc->hosts[i].used)
			hosts_used++;
	}
	for (i = 0; i < IFC_MAX_DPI_RULES; i++) {
		if (ifc->dpi[i].used)
			dpi_used++;
	}
	for (i = 0; i < AIROHA_NL_QDMA_CHANNELS; i++) {
		if (ifc->shaper_bps[i])
			shaper_cnt++;
	}

	seq_printf(m,
		   "engine=airoha_ifc_qos vip_slots=%u fe_vip_slots=%u user_slots=%u host_slots=%u hosts_used=%u dpi_rules_used=%u shaper_count=%u omci_gem=0x%x\n",
		   IFC_VIP_SLOTS, IFC_FE_VIP_SLOTS,
		   IFC_SLOTS - IFC_FIRST_USER_SLOT, IFC_MAX_HOST_RULES,
		   hosts_used, dpi_used, shaper_cnt, ifc->omci_gem);

	for (i = 0; i < AIROHA_NL_QDMA_CHANNELS; i++) {
		if (ifc->shaper_bps[i])
			seq_printf(m, "shaper qdma=wan ch=%u bps=%llu datarate_raw=%u\n",
				   i, ifc->shaper_bps[i],
				   ifc_read_chnl_datarate(ifc->qdma1, i));
		if (ifc->qdma0 && ifc->shaper_bps_lan[i])
			seq_printf(m, "shaper qdma=lan ch=%u bps=%llu datarate_raw=%u\n",
				   i, ifc->shaper_bps_lan[i],
				   ifc_read_chnl_datarate(ifc->qdma0, i));
	}

	for (i = 0; i < IFC_MAX_DPI_RULES; i++) {
		const struct ifc_dpi_rule *r = &ifc->dpi[i];

		if (!r->used)
			continue;
		seq_printf(m,
			   "dpi_rule idx=%u app=%s slot=%u mib=%u dscp=%u rate_kbps=%u\n",
			   i, r->name, r->slot, r->mib_id, r->dscp,
			   r->rate_kbps);
	}

	for (i = 0; i < IFC_SLOTS; i++) {
		bool is_vip = (i < IFC_VIP_SLOTS);
		bool used = is_vip || test_bit(i, ifc->user_used);
		u64 pkts = 0, bytes = 0;

		if (!mib_err) {
			mib_err = ifc_read_mib_locked(ifc, i, &pkts, &bytes);
			if (mib_err)
				seq_printf(m, "ifc_mib_error=%d\n", mib_err);
		}
		seq_printf(m,
			   "ifc_slot=%u role=%s used=%u packets=%llu bytes=%llu\n",
			   i, is_vip ? "vip" : "user", used ? 1U : 0U,
			   pkts, bytes);
	}
	mutex_unlock(&ifc->lock);
	return 0;
}

static int qos_stats_open(struct inode *inode, struct file *file)
{
	return single_open(file, qos_stats_show, NULL);
}

static const struct proc_ops qos_stats_ops = {
	.proc_open = qos_stats_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static int qos_hosts_show(struct seq_file *m, void *v)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	unsigned int i;

	if (!ifc)
		return -ENODEV;

	mutex_lock(&ifc->lock);
	for (i = 0; i < IFC_MAX_HOST_RULES; i++) {
		const struct ifc_host_rule *h = &ifc->hosts[i];

		if (!h->used)
			continue;
		seq_printf(m,
			   "slot=%u mac=%pM up_kbps=%u down_kbps=%u tx_packets=%llu tx_bytes=%llu rx_packets=%llu rx_bytes=%llu\n",
			   i, h->mac, h->up_kbps, h->down_kbps,
			   h->tx_packets, h->tx_bytes,
			   h->rx_packets, h->rx_bytes);
	}
	mutex_unlock(&ifc->lock);
	return 0;
}

static ssize_t qos_hosts_write(struct file *file, const char __user *ubuf,
			       size_t count, loff_t *ppos)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	char line[96], mac_str[20], trail;
	u8 mac[ETH_ALEN];
	u32 up_kbps = 0, down_kbps = 0;
	unsigned int i;
	char *cmd;
	int free_idx = -1, match_idx = -1;

	if (!ifc)
		return -ENODEV;
	if (count == 0 || count >= sizeof(line))
		return -EINVAL;
	if (copy_from_user(line, ubuf, count))
		return -EFAULT;
	line[count] = '\0';
	cmd = strim(line);

	if (!strcmp(cmd, "clear")) {
		mutex_lock(&ifc->lock);
		for (i = 0; i < IFC_MAX_HOST_RULES; i++) {
			if (!ifc->hosts[i].used)
				continue;
			trtcm_program_rate(ifc->qdma1,
					   AIROHA_QDMA_INGRESS_TRTCM_CFG,
					   AIROHA_QDMA_INGRESS_TRTCM_PARAM,
					   AIROHA_QDMA_INGRESS_TRTCM_DATA_LO,
					   i, 0);
			if (ifc->qdma0)
				trtcm_program_rate(ifc->qdma0,
						   AIROHA_QDMA_INGRESS_TRTCM_CFG,
						   AIROHA_QDMA_INGRESS_TRTCM_PARAM,
						   AIROHA_QDMA_INGRESS_TRTCM_DATA_LO,
						   i, 0);
		}
		memset(ifc->hosts, 0, sizeof(ifc->hosts));
		mutex_unlock(&ifc->lock);
		return count;
	}

	if (sscanf(cmd, "add %19s %u %u %c", mac_str, &up_kbps, &down_kbps,
		   &trail) == 3) {
		int target_idx;

		if (ifc_parse_mac(mac_str, mac))
			return -EINVAL;
		if (up_kbps > 10000000U || down_kbps > 10000000U)
			return -EINVAL;

		mutex_lock(&ifc->lock);
		for (i = 0; i < IFC_MAX_HOST_RULES; i++) {
			if (ifc->hosts[i].used &&
			    ether_addr_equal(ifc->hosts[i].mac, mac)) {
				match_idx = (int)i;
				break;
			}
			if (!ifc->hosts[i].used && free_idx < 0)
				free_idx = (int)i;
		}
		if (match_idx >= 0) {
			target_idx = match_idx;
			ifc->hosts[match_idx].up_kbps = up_kbps;
			ifc->hosts[match_idx].down_kbps = down_kbps;
		} else if (free_idx >= 0) {
			target_idx = free_idx;
			memset(&ifc->hosts[free_idx], 0,
			       sizeof(ifc->hosts[free_idx]));
			ifc->hosts[free_idx].used = true;
			ether_addr_copy(ifc->hosts[free_idx].mac, mac);
			ifc->hosts[free_idx].up_kbps = up_kbps;
			ifc->hosts[free_idx].down_kbps = down_kbps;
		} else {
			mutex_unlock(&ifc->lock);
			return -ENOSPC;
		}
		/* Wire host up/down limits to real QDMA1/QDMA0 Grp0 flow TRTCM meters. */
		trtcm_program_rate(ifc->qdma1,
				   AIROHA_QDMA_INGRESS_TRTCM_CFG,
				   AIROHA_QDMA_INGRESS_TRTCM_PARAM,
				   AIROHA_QDMA_INGRESS_TRTCM_DATA_LO,
				   (u32)target_idx, up_kbps);
		if (ifc->qdma0)
			trtcm_program_rate(ifc->qdma0,
					   AIROHA_QDMA_INGRESS_TRTCM_CFG,
					   AIROHA_QDMA_INGRESS_TRTCM_PARAM,
					   AIROHA_QDMA_INGRESS_TRTCM_DATA_LO,
					   (u32)target_idx, down_kbps);
		mutex_unlock(&ifc->lock);
		return count;
	}

	if (sscanf(cmd, "del %19s %c", mac_str, &trail) == 1) {
		if (ifc_parse_mac(mac_str, mac))
			return -EINVAL;

		mutex_lock(&ifc->lock);
		for (i = 0; i < IFC_MAX_HOST_RULES; i++) {
			if (ifc->hosts[i].used &&
			    ether_addr_equal(ifc->hosts[i].mac, mac)) {
				trtcm_program_rate(ifc->qdma1,
						   AIROHA_QDMA_INGRESS_TRTCM_CFG,
						   AIROHA_QDMA_INGRESS_TRTCM_PARAM,
						   AIROHA_QDMA_INGRESS_TRTCM_DATA_LO,
						   i, 0);
				if (ifc->qdma0)
					trtcm_program_rate(ifc->qdma0,
							   AIROHA_QDMA_INGRESS_TRTCM_CFG,
							   AIROHA_QDMA_INGRESS_TRTCM_PARAM,
							   AIROHA_QDMA_INGRESS_TRTCM_DATA_LO,
							   i, 0);
				memset(&ifc->hosts[i], 0,
				       sizeof(ifc->hosts[i]));
				break;
			}
		}
		mutex_unlock(&ifc->lock);
		return count;
	}

	return -EINVAL;
}

static int qos_hosts_open(struct inode *inode, struct file *file)
{
	return single_open(file, qos_hosts_show, NULL);
}

static const struct proc_ops qos_hosts_ops = {
	.proc_open = qos_hosts_open,
	.proc_read = seq_read,
	.proc_write = qos_hosts_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* ---- /proc/net/airoha_qos_aqm (QDMA0/1 HW Packet-Aging Head-Drop AQM) -- */

static int qos_aqm_show(struct seq_file *m, void *v)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	int idx;

	if (!ifc)
		return -ENODEV;

	mutex_lock(&ifc->lock);
	for (idx = 0; idx < 2; idx++) {
		void __iomem *qdma = idx ? ifc->qdma1 : ifc->qdma0;
		u32 cfg, drops;

		if (!qdma)
			continue;
		cfg = ioread32(qdma + AIROHA_QDMA_QOS_AGING_CFG);
		drops = ioread32(qdma + AIROHA_QDMA_DBG_AGING_DROP_NUM);
		seq_printf(m, "qdma=%s aging_en=%u method=%u fast_replace=%u aging_us=%u drops=%u\n",
			   idx ? "wan" : "lan",
			   !!(cfg & AIROHA_QDMA_QOS_AGING_EN),
			   !!(cfg & AIROHA_QDMA_QOS_AGING_METHOD),
			   !!(cfg & AIROHA_QDMA_QOS_AGING_FAST_REPL),
			   (cfg & AIROHA_QDMA_QOS_AGING_TIME_MASK) * 20U,
			   drops);
	}
	mutex_unlock(&ifc->lock);
	seq_puts(m, "# write: \"<lan|wan> <0|1> [aging_us] [fast_replace 0|1]\"\n");
	return 0;
}

static ssize_t qos_aqm_write(struct file *file, const char __user *ubuf,
			     size_t count, loff_t *ppos)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	char line[64], dir[8] = { 0 };
	u32 en = 0, aging_us = 20000U, fast_repl = 1U;
	void __iomem *qdma;
	u32 cfg, ticks;
	int n, i;

	if (!ifc)
		return -ENODEV;
	if (count == 0 || count >= sizeof(line))
		return -EINVAL;
	if (copy_from_user(line, ubuf, count))
		return -EFAULT;
	line[count] = '\0';

	n = sscanf(strim(line), "%7s %u %u %u", dir, &en, &aging_us, &fast_repl);
	if (n < 2)
		return -EINVAL;

	if (!strcmp(dir, "lan"))
		qdma = ifc->qdma0;
	else if (!strcmp(dir, "wan"))
		qdma = ifc->qdma1;
	else
		return -EINVAL;
	if (!qdma)
		return -ENODEV;

	ticks = clamp_t(u32, aging_us / 20U, 1U, 0xffffU);
	cfg = ticks;
	if (en)
		cfg |= AIROHA_QDMA_QOS_AGING_EN | AIROHA_QDMA_QOS_AGING_METHOD;
	if (fast_repl)
		cfg |= AIROHA_QDMA_QOS_AGING_FAST_REPL;

	mutex_lock(&ifc->lock);
	for (i = 0; i < 8; i++)
		iowrite32(en ? 0xffffffffU : 0U, qdma + AIROHA_QDMA_QOS_AGING_QEN(i));
	iowrite32(cfg, qdma + AIROHA_QDMA_QOS_AGING_CFG);
	mutex_unlock(&ifc->lock);
	return count;
}

static int qos_aqm_open(struct inode *inode, struct file *file)
{
	return single_open(file, qos_aqm_show, NULL);
}

static const struct proc_ops qos_aqm_ops = {
	.proc_open = qos_aqm_open,
	.proc_read = seq_read,
	.proc_write = qos_aqm_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* ---------------------------------------------------------------------- */
/* Probe / remove                                                         */
/* ---------------------------------------------------------------------- */

static int ifc_enable_engine(struct airoha_ifc *ifc)
{
	u32 val = ioread32(ifc->fe + AIROHA_FE_IFC_CFG_REG);

	val |= AIROHA_IFC_CFG_GLOBAL_EN | AIROHA_IFC_CFG_P0_EN |
	       AIROHA_IFC_CFG_OTHERS_EN | AIROHA_IFC_CFG_DPI_EN;
	iowrite32(val, ifc->fe + AIROHA_FE_IFC_CFG_REG);
	return 0;
}

static int ifc_probe(struct platform_device *pdev)
{
	struct airoha_ifc *ifc;
	struct resource *res;
	u32 ring_base, ring_size;
	int ret;

	ifc = devm_kzalloc(&pdev->dev, sizeof(*ifc), GFP_KERNEL);
	if (!ifc)
		return -ENOMEM;
	ifc->dev = &pdev->dev;
	ifc->omci_gem = omci_gem;
	mutex_init(&ifc->lock);
	bitmap_zero(ifc->user_used, IFC_SLOTS);
	memset(ifc->sla_ch, -1, sizeof(ifc->sla_ch));

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (res)
		ifc->fe = devm_ioremap(&pdev->dev, res->start, resource_size(res));
	else
		ifc->fe = devm_ioremap(&pdev->dev, AIROHA_FE_BASE, 0x4000);
	if (!ifc->fe)
		return -ENOMEM;
	ifc->qdma0 = devm_ioremap(&pdev->dev, AIROHA_QDMA0_LAN_BASE, 0x2000);
	if (!ifc->qdma0)
		return -ENOMEM;
	ifc->qdma1 = devm_ioremap(&pdev->dev, AIROHA_QDMA1_WAN_BASE, 0x2000);
	if (!ifc->qdma1)
		return -ENOMEM;
	ifc->scu = devm_ioremap(&pdev->dev, AIROHA_SCU_BASE, 0x1000);
	if (!ifc->scu)
		return -ENOMEM;

	/* Verify the host QDMA driver has provisioned VIP ring 15.  This
	 * driver only directs packets there; it never reallocates the ring.
	 */
	ring_base = ioread32(ifc->qdma1 + AIROHA_QDMA_RX_DSCP_BASE_REG(IFC_VIP_RING));
	ring_size = ioread32(ifc->qdma1 + AIROHA_QDMA_RX_RING_SIZE_REG(IFC_VIP_RING));
	if (!ring_base)
		dev_warn(ifc->dev,
			 "QDMA1 RX ring 15 is not provisioned; VIP cage points to an unconfigured ring\n");
	else
		dev_info(ifc->dev,
			 "QDMA1 RX ring 15 base %#x ring_cfg %#x (VIP cage ring)\n",
			 ring_base, ring_size);

	mutex_lock(&ifc->lock);
	/* clear tables first, then build VIP cage and enable the engine */
	ret = ifc_program_vip_rules(ifc);
	if (!ret)
		ifc_program_vip_table(ifc);
	if (!ret)
		ifc_enable_engine(ifc);
	mutex_unlock(&ifc->lock);
	if (ret)
		return ret;

	platform_set_drvdata(pdev, ifc);
	WRITE_ONCE(g_ifc, ifc);
	ret = genl_register_family(&airoha_qos_genl_family);
	if (ret) {
		WRITE_ONCE(g_ifc, NULL);
		return ret;
	}
	ret = genl_register_family(&airoha_soc_genl_family);
	if (ret) {
		genl_unregister_family(&airoha_qos_genl_family);
		WRITE_ONCE(g_ifc, NULL);
		return ret;
	}
	ifc->proc_stats = proc_create("airoha_qos_stats", 0444,
				      init_net.proc_net, &qos_stats_ops);
	if (!ifc->proc_stats)
		dev_warn(ifc->dev, "failed to create /proc/net/airoha_qos_stats\n");
	ifc->proc_hosts = proc_create("airoha_qos_hosts", 0644,
				      init_net.proc_net, &qos_hosts_ops);
	if (!ifc->proc_hosts)
		dev_warn(ifc->dev, "failed to create /proc/net/airoha_qos_hosts\n");
	ifc->proc_aqm = proc_create("airoha_qos_aqm", 0644,
				    init_net.proc_net, &qos_aqm_ops);
	if (!ifc->proc_aqm)
		dev_warn(ifc->dev, "failed to create /proc/net/airoha_qos_aqm\n");
	dev_info(ifc->dev, "IFC VIP cage installed (8 VIP TCAM slots + %u FE_VIP slots %u..%u, ring 15 nodrop)\n",
		 IFC_FE_VIP_SLOTS, IFC_FE_VIP_BASE,
		 IFC_FE_VIP_BASE + IFC_FE_VIP_SLOTS - 1);
	return 0;
}

static void ifc_remove(struct platform_device *pdev)
{
	struct airoha_ifc *ifc = platform_get_drvdata(pdev);
	unsigned int slot;

	if (!ifc)
		return;
	if (ifc->proc_aqm) {
		proc_remove(ifc->proc_aqm);
		ifc->proc_aqm = NULL;
	}
	if (ifc->proc_hosts) {
		proc_remove(ifc->proc_hosts);
		ifc->proc_hosts = NULL;
	}
	if (ifc->proc_stats) {
		proc_remove(ifc->proc_stats);
		ifc->proc_stats = NULL;
	}
	genl_unregister_family(&airoha_soc_genl_family);
	genl_unregister_family(&airoha_qos_genl_family);
	WRITE_ONCE(g_ifc, NULL);
	mutex_lock(&ifc->lock);
	for (slot = IFC_FE_VIP_BASE; slot < IFC_FE_VIP_BASE + IFC_FE_VIP_SLOTS; slot++)
		iowrite32(0, ifc->fe + AIROHA_FE_VIP_EN_REG(slot));
	for (slot = 0; slot < IFC_VIP_SLOTS; slot++)
		ifc_rule_clear(ifc, slot);
	mutex_unlock(&ifc->lock);
}

int airoha_ifc_set_omci_gem(u16 gem)
{
	struct airoha_ifc *ifc = READ_ONCE(g_ifc);
	u32 rule[AIROHA_IFC_RULE_WORDS];
	u32 act[AIROHA_IFC_ACTION_WORDS];
	int ret;

	if (!ifc)
		return -ENODEV;
	if (gem >= 4096U)
		return -EINVAL;

	mutex_lock(&ifc->lock);
	ifc->omci_gem = gem;
	ifc_rule_build_type0(rule, ((u32)gem) << IFC_T0_W1_GEM_LLID_SHIFT, 0);
	ifc_vip_build_action(act, 0, IFC_VIP_RING);
	ret = ifc_rule_write(ifc, 0, rule, act);
	mutex_unlock(&ifc->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(airoha_ifc_set_omci_gem);

static const struct of_device_id ifc_of_match[] = {
	{ .compatible = "airoha,en7581-ifc" },
	{ .compatible = "airoha,an7581-ifc" },
	{ .compatible = "airoha,en7583-ifc" },
	{ .compatible = "airoha,en7583-ifc-qos" },
	{ .compatible = "airoha,en7552-ifc" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, ifc_of_match);

static struct platform_driver ifc_driver = {
	.probe = ifc_probe,
	.remove = ifc_remove,
	.driver = {
		.name = "airoha-ifc-qos",
		.of_match_table = ifc_of_match,
	},
};
module_platform_driver(ifc_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Airoha IFC VIP cage and QoS classifier driver");
