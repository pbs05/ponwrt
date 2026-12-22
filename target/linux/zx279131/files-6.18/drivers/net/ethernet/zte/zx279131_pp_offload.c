// SPDX-License-Identifier: GPL-2.0-only
/*
 * ZTE ZX279131 Packet Processor (PP CLA + UOPC/DOPC) Hardware Flow Offload
 */

#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/etherdevice.h>
#include <linux/hashtable.h>
#include <linux/if_arp.h>
#include <linux/if_bridge.h>
#include <linux/if_ether.h>
#include <linux/if_pppox.h>
#include <linux/if_vlan.h>
#include <linux/in.h>
#include <linux/in6.h>
#include <linux/inetdevice.h>
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/jhash.h>
#include <linux/jiffies.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/netfilter_bridge.h>
#include <linux/netfilter_netdev.h>
#include <linux/notifier.h>
#include <linux/ppp_defs.h>
#include <linux/rcupdate.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/tcp.h>
#include <linux/udp.h>
#include <linux/unaligned.h>
#include <net/cfg80211.h>
#include <net/flow_offload.h>
#include <net/gso.h>
#include <net/ip.h>
#include <net/ipv6.h>
#include <net/netfilter/nf_flow_table.h>
#include <net/pkt_cls.h>

#include "zx279131_eth.h"

#define ZX_PP_HASH_SIZE		1024
#define ZX_PP_STAT_SLOTS	2048
#define ZX_PP_NH_SLOTS		512
#define ZX_PP_VLAN_SLOTS	256
#define ZX_PP_FLOW_SLOTS	1024
#define ZX_PP_ONU_MAC_SLOTS	16
#define ZX_PP_EGRESS_CTX_SLOTS	8

#define ZX_PP_MTU_VALUE		0x79eU

#define ZX_PP_DIR_UP		0
#define ZX_PP_DIR_DN		1
#define ZX_PP_PORT_PON_IN	0x20U

#define ZX_PP_RULE_L3_V4	0x2cU
#define ZX_PP_RULE_L3_V6	0x31U

#define SW_ONU_MAC_LO(s)	(0x00140U + ((s) * 8U))
#define SW_ONU_MAC_HI(s)	(0x00144U + ((s) * 8U))
#define PP_ONU_MAC_LO(s)	((s) < 8 ? (0x0004U + ((s) * 8U)) : \
					   (0x04a0U + (((s) - 8U) * 8U)))
#define PP_ONU_MAC_HI(s)	((s) < 8 ? (0x0008U + ((s) * 8U)) : \
					   (0x04a4U + (((s) - 8U) * 8U)))
#define PP_PPPOE_SID(s)		((s) < 8 ? (0x00c0U + ((s) * 4U)) : \
					   (0x0440U + (((s) - 8U) * 4U)))
#define PP_SNAT_SIP(s)		((s) < 8 ? (0x0280U + ((s) * 4U)) : \
					   (0x0460U + (((s) - 8U) * 4U)))

#define PP_CLA_LOCAL_IPV4	0x0405cU
#define PP_CLA_RCL_OTH_IDX	0x04098U
#define PP_CLA_MTU_UP		0x4488U

struct zx_pp_smac_ctx {
	bool used;
	bool has_snat_ip;
	bool has_pppoe;
	u8 mac[ETH_ALEN];
	u32 snat_sip; /* host order IPv4 */
	u16 pppoe_sid; /* host order */
	u32 refcnt;
};

struct zx_pp_rx_mac_slot {
	bool used;
	u8 mac[ETH_ALEN];
	u32 refcnt;
};

struct zx_pp_nh_entry {
	bool used;
	u8 dmac[ETH_ALEN];
	u32 dnat_dip; /* host order IPv4, 0 if none */
	u32 refcnt;
};

struct zx_pp_vlan_entry {
	bool used;
	u16 vid;
	u8 pcp;
	u32 refcnt;
};

struct zx_pp_flow_op {
	bool used;
	bool tx_pppoe;
	bool rx_pppoe;
	bool rx_vlan;
	bool tx_vlan;
	bool is_ipv6;
	u16 vlan_idx;
	u32 refcnt;
};

struct zx_pp_opc_state {
	struct zx_pp_nh_entry nh[ZX_PP_NH_SLOTS];
	struct zx_pp_vlan_entry vlan[ZX_PP_VLAN_SLOTS];
	struct zx_pp_flow_op flow[ZX_PP_FLOW_SLOTS];
};

struct zx_pp_flow_entry {
	struct hlist_node hnode;
	struct list_head list;
	struct hlist_node up_wifi_hnode;
	struct rcu_head rcu;
	unsigned long cookie;
	const void *block;

	u16 hash_addr;
	u16 stat_idx;
	u16 flow_id;
	u16 nh_idx;
	u16 vlan_idx;
	u8 dir;
	u8 rule_idx;
	u8 in_port;
	u8 out_port;
	u8 tcont_idx;
	u16 gem_id;
	u8 smac_idx;
	s8 rx_mac_slot[2];
	bool is_bridge;
	bool is_ipv6;
	bool is_wifi_in;
	bool in_up_wifi_ht;
	bool rx_vlan;
	bool tx_vlan;
	bool rx_pppoe;
	bool tx_pppoe;
	bool has_vlan_op;
	u16 rx_vid;
	u16 tx_vid;
	u8 tx_pcp;
	u16 pppoe_sid;
	int in_ifindex;
	int out_ifindex;

	u8 wifi_chan;
	u8 wifi_ssid;
	u16 max_l3_len;
	u8 match_router_mac[ETH_ALEN];
	u8 l4_proto;
	__be16 sport_be;
	__be16 dport_be;
	__be32 sip4_be;
	__be32 dip4_be;
	struct in6_addr sip6;
	struct in6_addr dip6;

	u64 last_bytes;
	u64 total_bytes;
	u32 last_raw0;
	u32 last_raw1;
	unsigned long last_used;
};

struct zx_pp_wifi_slot {
	bool used;
	bool indr_bound;
	bool hook_registered;
	int ifindex;
	char name[IFNAMSIZ];
	struct net_device *dev;
	struct nf_hook_ops ingress_hook;
};

struct zx_pp_block_ctx {
	struct zx_eth *eth;
	const void *block;
	bool is_bridge;
	bool is_indr;
	int ifindex;
};

struct zx_pp_offload {
	struct zx_eth *eth;
	struct mutex lock;
	DECLARE_HASHTABLE(flow_ht, 10);
	DECLARE_HASHTABLE(up_wifi_ht, 10);
	atomic_t up_wifi_flows;
	struct list_head flow_list;
	struct list_head block_cb_list;
	unsigned long hash_used[BITS_TO_LONGS(ZX_PP_HASH_SIZE)];

	struct zx_pp_smac_ctx egress_ctx[ZX_PP_EGRESS_CTX_SLOTS];
	struct zx_pp_rx_mac_slot rx_macs[ZX_PP_ONU_MAC_SLOTS - ZX_PP_EGRESS_CTX_SLOTS];
	struct zx_pp_opc_state opc[2];
	struct zx_pp_wifi_slot wifi_slots[ZX_IDM_WIFI_SLOTS];

	struct notifier_block netdev_nb;
	bool nb_registered;
	struct notifier_block inetaddr_nb;
	bool inet_nb_registered;
	bool indr_registered;
	u32 local_ipv4;

	struct dentry *dbg_dir;
	struct dentry *dbg_file;
	struct dentry *dbg_enable;
	struct dentry *dbg_reg;
	struct dentry *dbg_sw_reg;

	u32 orig_cla_cfg0;
	u32 orig_cla_cfg2;
	u32 orig_ttl_cfg;
	u32 orig_oth_idx;
	u32 orig_outspace;
	u32 orig_cla_en;

	bool enabled;
	bool hw_cla_active;
	u32 dbg_reg_off;
	u32 dbg_sw_reg_off;
	u32 dn_flows_active;
	u32 flows_active;
	u64 flows_added;
	u64 flows_deleted;
	u64 flows_failed;
	u64 hw_bytes_total;
};

static const u32 zx_pp_crc_polys[4] = {
	0x04c11db7U,
	0x1edc6f41U,
	0xf4acfb13U,
	0x32583499U,
};

static int zx_pp_cla_wait_ready(struct zx_eth *eth)
{
	int i;

	for (i = 0; i < 1000; i++) {
		if (pp_r(eth, PP_CLA_RW_STAT) & BIT(0))
			return 0;
		udelay(1);
	}
	dev_warn_ratelimited(eth->dev, "PP CLA indirect RAM timeout\n");
	return -ETIMEDOUT;
}

static int zx_pp_cla_write(struct zx_eth *eth, u32 ram_id, u32 addr,
			   const u32 *data, int nwords)
{
	int ret, i;

	ret = zx_pp_cla_wait_ready(eth);
	if (ret)
		return ret;

	pp_w(eth, PP_CLA_RW_CMD,
	     ((ram_id & 0x1fU) << 21) | (addr & 0x1fffffU));
	ret = zx_pp_cla_wait_ready(eth);
	if (ret)
		return ret;

	for (i = nwords - 1; i >= 1; i--)
		pp_w(eth, PP_CLA_RW_DATA(i), data[i]);

	/* Writing data[0] (0x433c) triggers the hardware indirect write. */
	pp_w(eth, PP_CLA_RW_DATA(0), data[0]);
	return zx_pp_cla_wait_ready(eth);
}

static int zx_pp_cla_read(struct zx_eth *eth, u32 ram_id, u32 addr,
			  u32 *data, int nwords)
{
	int ret, i;

	ret = zx_pp_cla_wait_ready(eth);
	if (ret)
		return ret;

	pp_w(eth, PP_CLA_RW_CMD,
	     BIT(27) | ((ram_id & 0x1fU) << 21) | (addr & 0x1fffffU));
	ret = zx_pp_cla_wait_ready(eth);
	if (ret)
		return ret;

	for (i = 0; i < nwords; i++)
		data[i] = pp_r(eth, PP_CLA_RW_DATA(i));
	return 0;
}

static int zx_pp_cla_write_hash(struct zx_eth *eth, u16 hash_addr,
				const u32 *data)
{
	u32 ram_id, off;

	if (hash_addr < 0x100U) {
		ram_id = 2U;
		off = hash_addr;
	} else if (hash_addr < 0x200U) {
		ram_id = 3U;
		off = hash_addr - 0x100U;
	} else if (hash_addr < 0x280U) {
		ram_id = 4U;
		off = hash_addr - 0x200U;
	} else if (hash_addr < 0x300U) {
		ram_id = 5U;
		off = hash_addr - 0x280U;
	} else if (hash_addr < 0x340U) {
		ram_id = 20U;
		off = hash_addr - 0x300U;
	} else if (hash_addr < 0x380U) {
		ram_id = 21U;
		off = hash_addr - 0x340U;
	} else if (hash_addr < 0x3c0U) {
		ram_id = 22U;
		off = hash_addr - 0x380U;
	} else {
		ram_id = 23U;
		off = hash_addr - 0x3c0U;
	}

	return zx_pp_cla_write(eth, ram_id, off, data, 18);
}

static int zx_pp_opc_wait_ready(struct zx_eth *eth, u8 dir)
{
	u32 base = dir ? PP_DOPC_BASE : PP_UOPC_BASE;
	int i;

	for (i = 0; i < 1000; i++) {
		if (pp_r(eth, base + 0x18U) & BIT(0))
			return 0;
		udelay(1);
	}
	dev_warn_ratelimited(eth->dev, "PP %s indirect RAM timeout\n",
			     dir ? "DOPC" : "UOPC");
	return -ETIMEDOUT;
}

static int zx_pp_opc_write(struct zx_eth *eth, u8 dir, u32 ram_id, u32 addr,
			   u32 w0, u32 w1, u32 w2)
{
	u32 base = dir ? PP_DOPC_BASE : PP_UOPC_BASE;
	int ret;

	ret = zx_pp_opc_wait_ready(eth, dir);
	if (ret)
		return ret;

	pp_w(eth, base + 0x14U, ((ram_id & 0x1fU) << 22) | (addr & 0xfffffU));
	ret = zx_pp_opc_wait_ready(eth, dir);
	if (ret)
		return ret;

	pp_w(eth, base + 0x28U, 0);
	pp_w(eth, base + 0x24U, w2);
	pp_w(eth, base + 0x20U, w1);
	/* Writing data[0] (+0x1c) triggers the OPC indirect write. */
	pp_w(eth, base + 0x1cU, w0);
	return zx_pp_opc_wait_ready(eth, dir);
}

static void zx_pp_write_onu_mac_hw(struct zx_eth *eth, u32 slot, const u8 *mac)
{
	u32 lo = get_unaligned_be32(mac + 2);
	u32 hi = get_unaligned_be16(mac);
	u32 cur;

	pp_w(eth, PP_ONU_MAC_LO(slot), lo);
	cur = pp_r(eth, PP_ONU_MAC_HI(slot)) & ~0xffffU;
	pp_w(eth, PP_ONU_MAC_HI(slot), cur | hi);
	sw_w(eth, SW_ONU_MAC_LO(slot), lo);
	cur = sw_r(eth, SW_ONU_MAC_HI(slot)) & ~0xffffU;
	sw_w(eth, SW_ONU_MAC_HI(slot), cur | hi);
}

static void zx_pp_clear_onu_mac_hw(struct zx_eth *eth, u32 slot)
{
	static const u8 zero_mac[ETH_ALEN] = { 0 };

	zx_pp_write_onu_mac_hw(eth, slot, zero_mac);
}

static int zx_pp_rx_mac_acquire(struct zx_pp_offload *offload, const u8 *mac)
{
	int i, free_slot = -1;

	if (!mac || is_zero_ether_addr(mac) || is_multicast_ether_addr(mac))
		return -1;

	for (i = 0; i < ARRAY_SIZE(offload->rx_macs); i++) {
		if (offload->rx_macs[i].used &&
		    ether_addr_equal(offload->rx_macs[i].mac, mac)) {
			offload->rx_macs[i].refcnt++;
			return i;
		}
		if (!offload->rx_macs[i].used && free_slot < 0)
			free_slot = i;
	}

	if (free_slot < 0)
		return -1;

	offload->rx_macs[free_slot].used = true;
	ether_addr_copy(offload->rx_macs[free_slot].mac, mac);
	offload->rx_macs[free_slot].refcnt = 1;
	zx_pp_write_onu_mac_hw(offload->eth,
			       ZX_PP_EGRESS_CTX_SLOTS + free_slot, mac);
	return free_slot;
}

static void zx_pp_rx_mac_release(struct zx_pp_offload *offload, int slot)
{
	if (slot < 0 || slot >= ARRAY_SIZE(offload->rx_macs))
		return;
	if (!offload->rx_macs[slot].used)
		return;
	if (--offload->rx_macs[slot].refcnt == 0) {
		offload->rx_macs[slot].used = false;
		eth_zero_addr(offload->rx_macs[slot].mac);
		zx_pp_clear_onu_mac_hw(offload->eth,
				       ZX_PP_EGRESS_CTX_SLOTS + slot);
	}
}

static int zx_pp_egress_ctx_acquire(struct zx_pp_offload *offload,
				    const u8 *mac, bool has_snat_ip,
				    u32 snat_sip, bool has_pppoe,
				    u16 pppoe_sid, u8 *idx_out)
{
	int i, free_slot = -1;

	/* Reserve slot 0 for base_mac programmed by zx_pp_write_mac(). */
	for (i = 1; i < ZX_PP_EGRESS_CTX_SLOTS; i++) {
		struct zx_pp_smac_ctx *c = &offload->egress_ctx[i];

		if (!c->used) {
			if (free_slot < 0)
				free_slot = i;
			continue;
		}
		if (!ether_addr_equal(c->mac, mac))
			continue;
		if (has_snat_ip && c->has_snat_ip && c->snat_sip != snat_sip)
			continue;
		if (has_pppoe && c->has_pppoe && c->pppoe_sid != pppoe_sid)
			continue;

		if (has_snat_ip && !c->has_snat_ip) {
			c->has_snat_ip = true;
			c->snat_sip = snat_sip;
			pp_w(offload->eth, PP_SNAT_SIP(i), snat_sip);
		}
		if (has_pppoe && !c->has_pppoe) {
			c->has_pppoe = true;
			c->pppoe_sid = pppoe_sid;
			pp_w(offload->eth, PP_PPPOE_SID(i), pppoe_sid);
		}
		c->refcnt++;
		*idx_out = i;
		return 0;
	}

	if (free_slot < 0)
		return -ENOSPC;

	offload->egress_ctx[free_slot].used = true;
	ether_addr_copy(offload->egress_ctx[free_slot].mac, mac);
	offload->egress_ctx[free_slot].has_snat_ip = has_snat_ip;
	offload->egress_ctx[free_slot].snat_sip = snat_sip;
	offload->egress_ctx[free_slot].has_pppoe = has_pppoe;
	offload->egress_ctx[free_slot].pppoe_sid = pppoe_sid;
	offload->egress_ctx[free_slot].refcnt = 1;

	zx_pp_write_onu_mac_hw(offload->eth, free_slot, mac);
	if (has_snat_ip)
		pp_w(offload->eth, PP_SNAT_SIP(free_slot), snat_sip);
	if (has_pppoe)
		pp_w(offload->eth, PP_PPPOE_SID(free_slot), pppoe_sid);

	*idx_out = free_slot;
	return 0;
}

static void zx_pp_egress_ctx_release(struct zx_pp_offload *offload, u8 slot)
{
	struct zx_pp_smac_ctx *c;

	if (slot == 0 || slot >= ZX_PP_EGRESS_CTX_SLOTS)
		return;
	c = &offload->egress_ctx[slot];
	if (!c->used)
		return;
	if (--c->refcnt == 0) {
		c->used = false;
		c->has_snat_ip = false;
		c->has_pppoe = false;
		c->snat_sip = 0;
		c->pppoe_sid = 0;
		eth_zero_addr(c->mac);
		zx_pp_clear_onu_mac_hw(offload->eth, slot);
		pp_w(offload->eth, PP_SNAT_SIP(slot), 0);
		pp_w(offload->eth, PP_PPPOE_SID(slot), 0);
	}
}

static int zx_pp_nh_acquire(struct zx_pp_offload *offload, u8 dir,
			    const u8 *dmac, u32 dnat_dip, u16 *idx_out)
{
	struct zx_pp_nh_entry *tbl = offload->opc[dir].nh;
	int i, free_slot = -1;

	for (i = 0; i < ZX_PP_NH_SLOTS; i++) {
		if (tbl[i].used && tbl[i].dnat_dip == dnat_dip &&
		    ether_addr_equal(tbl[i].dmac, dmac)) {
			tbl[i].refcnt++;
			*idx_out = i;
			return 0;
		}
		if (!tbl[i].used && free_slot < 0)
			free_slot = i;
	}

	if (free_slot < 0)
		return -ENOSPC;

	tbl[free_slot].used = true;
	ether_addr_copy(tbl[free_slot].dmac, dmac);
	tbl[free_slot].dnat_dip = dnat_dip;
	tbl[free_slot].refcnt = 1;

	zx_pp_opc_write(offload->eth, dir, 1, free_slot, dnat_dip,
			get_unaligned_be32(dmac + 2),
			get_unaligned_be16(dmac));
	*idx_out = free_slot;
	return 0;
}

static void zx_pp_nh_release(struct zx_pp_offload *offload, u8 dir, u16 idx)
{
	struct zx_pp_nh_entry *e;

	if (idx >= ZX_PP_NH_SLOTS)
		return;
	e = &offload->opc[dir].nh[idx];
	if (!e->used)
		return;
	if (--e->refcnt == 0) {
		e->used = false;
		eth_zero_addr(e->dmac);
		e->dnat_dip = 0;
	}
}

static int zx_pp_vlan_acquire(struct zx_pp_offload *offload, u8 dir,
			      u16 vid, u8 pcp, u16 *idx_out)
{
	struct zx_pp_vlan_entry *tbl = offload->opc[dir].vlan;
	int i, free_slot = -1;

	for (i = 0; i < ZX_PP_VLAN_SLOTS; i++) {
		if (tbl[i].used && tbl[i].vid == vid && tbl[i].pcp == pcp) {
			tbl[i].refcnt++;
			*idx_out = i;
			return 0;
		}
		if (!tbl[i].used && free_slot < 0)
			free_slot = i;
	}

	if (free_slot < 0)
		return -ENOSPC;

	tbl[free_slot].used = true;
	tbl[free_slot].vid = vid;
	tbl[free_slot].pcp = pcp;
	tbl[free_slot].refcnt = 1;

	zx_pp_opc_write(offload->eth, dir, 2, free_slot,
			(((u32)pcp & 0x7U) << 29) | (((u32)vid & 0xfffU) << 16),
			0xffU, 0);
	*idx_out = free_slot;
	return 0;
}

static void zx_pp_vlan_release(struct zx_pp_offload *offload, u8 dir, u16 idx)
{
	struct zx_pp_vlan_entry *e;

	if (idx >= ZX_PP_VLAN_SLOTS)
		return;
	e = &offload->opc[dir].vlan[idx];
	if (!e->used)
		return;
	if (--e->refcnt == 0) {
		e->used = false;
		e->vid = 0;
		e->pcp = 0;
	}
}

static int zx_pp_flow_op_acquire(struct zx_pp_offload *offload, u8 dir,
				 bool rx_vlan, bool tx_vlan, bool rx_pppoe,
				 bool tx_pppoe, bool is_ipv6, u16 tx_vid,
				 u8 tx_pcp, u16 *flow_id_out,
				 u16 *vlan_idx_out)
{
	struct zx_pp_flow_op *tbl = offload->opc[dir].flow;
	bool need_vlan_idx = (!rx_vlan && tx_vlan) || (rx_vlan && tx_vlan) ||
			     (rx_vlan && !tx_vlan);
	u32 cmds[8] = { 0 };
	u32 vlan_word = 0, cmd_base, flags_2_0;
	u16 vlan_idx = 0;
	int ncmds = 0, i, free_slot = -1, ret;

	*vlan_idx_out = 0;

	if (!rx_pppoe && !tx_pppoe && !need_vlan_idx) {
		*flow_id_out = 0;
		return 0;
	}

	if (!rx_vlan && tx_vlan)
		vlan_word = 0x0006aa80U;
	else if (rx_vlan && tx_vlan)
		vlan_word = 0x0007aa80U;
	else if (rx_vlan && !tx_vlan)
		vlan_word = 0x00090000U;

	if (need_vlan_idx) {
		ret = zx_pp_vlan_acquire(offload, dir,
					 tx_vlan ? tx_vid : 0,
					 tx_vlan ? tx_pcp : 0,
					 &vlan_idx);
		if (ret)
			return ret;
		*vlan_idx_out = vlan_idx;
	}

	for (i = 1; i < ZX_PP_FLOW_SLOTS; i++) {
		if (tbl[i].used &&
		    tbl[i].rx_vlan == rx_vlan &&
		    tbl[i].tx_vlan == tx_vlan &&
		    tbl[i].rx_pppoe == rx_pppoe &&
		    tbl[i].tx_pppoe == tx_pppoe &&
		    tbl[i].is_ipv6 == is_ipv6 &&
		    tbl[i].vlan_idx == vlan_idx) {
			if (need_vlan_idx)
				zx_pp_vlan_release(offload, dir, vlan_idx);
			tbl[i].refcnt++;
			*flow_id_out = i;
			return 0;
		}
		if (!tbl[i].used && free_slot < 0)
			free_slot = i;
	}

	if (free_slot < 0) {
		if (need_vlan_idx)
			zx_pp_vlan_release(offload, dir, vlan_idx);
		return -ENOSPC;
	}

	cmds[ncmds++] = 0x00020006U;
	if (tx_pppoe) {
		if (vlan_word)
			cmds[ncmds++] = vlan_word;
		cmds[ncmds++] = 0x00028000U;
		cmds[ncmds++] = 0x00058864U;
		cmds[ncmds++] = 0x008a0000U;
		flags_2_0 = 2U;
	} else if (rx_pppoe) {
		if (vlan_word)
			cmds[ncmds++] = vlan_word;
		cmds[ncmds++] = 0x00028000U;
		cmds[ncmds++] = is_ipv6 ? 0x000586ddU : 0x00050800U;
		cmds[ncmds++] = 0x00830004U;
		flags_2_0 = 2U;
	} else {
		cmds[ncmds++] = vlan_word | 0x00800000U;
		flags_2_0 = 0U;
	}

	cmd_base = 1U + ((u32)(free_slot - 1) * 8U);
	for (i = 0; i < 8; i++)
		zx_pp_opc_write(offload->eth, dir, 3, cmd_base + i, cmds[i], 0, 0);

	zx_pp_opc_write(offload->eth, dir, 0, free_slot,
			0xf0000000U | (cmd_base << 15) |
			(need_vlan_idx ? (((u32)vlan_idx & 0xfffU) << 3) : 0U) |
			flags_2_0,
			0x000000ffU, 0);

	tbl[free_slot].used = true;
	tbl[free_slot].rx_vlan = rx_vlan;
	tbl[free_slot].tx_vlan = tx_vlan;
	tbl[free_slot].rx_pppoe = rx_pppoe;
	tbl[free_slot].tx_pppoe = tx_pppoe;
	tbl[free_slot].is_ipv6 = is_ipv6;
	tbl[free_slot].vlan_idx = vlan_idx;
	tbl[free_slot].refcnt = 1;

	*flow_id_out = free_slot;
	return 0;
}

static void zx_pp_flow_op_release(struct zx_pp_offload *offload, u8 dir,
				  u16 flow_id, bool has_vlan_op)
{
	struct zx_pp_flow_op *e;

	if (flow_id == 0 || flow_id >= ZX_PP_FLOW_SLOTS)
		return;
	e = &offload->opc[dir].flow[flow_id];
	if (!e->used)
		return;
	if (--e->refcnt == 0) {
		u16 vlan_idx = e->vlan_idx;
		bool release_vlan = e->rx_vlan || e->tx_vlan;

		e->used = false;
		e->vlan_idx = 0;
		zx_pp_opc_write(offload->eth, dir, 0, flow_id, 0, 0xffU, 0);
		if (has_vlan_op || release_vlan)
			zx_pp_vlan_release(offload, dir, vlan_idx);
	}
}

static void zx_pp_set_bits(u32 w[18], int bitpos, u32 val, int width)
{
	int i;

	for (i = 0; i < width; i++) {
		int b = bitpos + i;
		int word = b >> 5;
		int shift = b & 31;

		if (val & BIT(i))
			w[word] |= BIT(shift);
		else
			w[word] &= ~BIT(shift);
	}
}

static u16 zx_pp_get_bits16(const u32 w[18], int bitpos)
{
	int word = bitpos >> 5;
	int shift = bitpos & 31;
	u64 v = w[word];

	if (shift + 16 > 32 && word + 1 < 18)
		v |= (u64)w[word + 1] << 32;

	return (u16)((v >> shift) & 0xffffU);
}

static u32 zx_pp_crc32_way(u32 poly, const u8 key46[46])
{
	u32 crc = 0;
	int i, b;

	for (i = 45; i >= 0; i--) {
		crc ^= ((u32)key46[i] << 24);
		for (b = 0; b < 8; b++) {
			if (crc & 0x80000000U)
				crc = (crc << 1) ^ poly;
			else
				crc <<= 1;
		}
	}
	return crc & 0xffffU;
}

static u16 zx_pp_way_addr(u32 way, u32 crc16)
{
	switch (way) {
	case 0:
		return crc16 & 0xffU;
	case 1:
		return 0x100U + (crc16 & 0xffU);
	case 2:
		return 0x200U + (crc16 & 0x7fU);
	case 3:
		return 0x280U + (crc16 & 0x7fU);
	case 4:
		return 0x300U + (crc16 & 0x3fU);
	case 5:
		return 0x340U + (crc16 & 0x3fU);
	case 6:
		return 0x380U + (crc16 & 0x3fU);
	default:
		return 0x3c0U + (crc16 & 0x3fU);
	}
}

static int zx_pp_alloc_hash_addr(struct zx_pp_offload *offload, const u32 w[18],
				 u16 *addr_out)
{
	u32 w_hash[18];
	u8 key46[46];
	u32 crc[4];
	int i;

	memcpy(w_hash, w, sizeof(w_hash));
	w_hash[14] &= ~0xff000000U;

	for (i = 0; i < 23; i++) {
		u16 hw = zx_pp_get_bits16(w_hash, 110 + (i * 16));

		key46[(2 * i)] = hw & 0xffU;
		key46[(2 * i) + 1] = hw >> 8;
	}

	for (i = 0; i < 4; i++)
		crc[i] = zx_pp_crc32_way(zx_pp_crc_polys[i], key46);

	for (i = 0; i < 8; i++) {
		u16 cand = zx_pp_way_addr(i, crc[i & 3]);

		if (!test_bit(cand, offload->hash_used)) {
			set_bit(cand, offload->hash_used);
			*addr_out = cand;
			return 0;
		}
	}

	return -ENOSPC;
}

static int zx_pp_program_cla_tables(struct zx_eth *eth)
{
	static const u32 v4_l3[18] = {
		[0] = 0x0016a492U, [1] = 0x80000000U, [2] = 0x2100e0c0U,
		[3] = 0x00002001U, [6] = 0xf0000000U, [7] = 0xfffff00fU,
		[8] = 0xffffffffU, [9] = 0xffffffffU, [10] = 0x00000fffU,
	};
	static const u32 v6_l3[18] = {
		[0] = 0xdb6db6dbU, [1] = 0x616b6db6U, [2] = 0xe0c0a080U,
		[3] = 0x61412100U, [4] = 0xe1c1a181U, [5] = 0x62422201U,
		[6] = 0x00002002U, [7] = 0xfffffff0U, [8] = 0xffffffffU,
		[9] = 0xffffffffU, [10] = 0xffffffffU, [11] = 0xffffffffU,
		[12] = 0xffffffffU, [13] = 0xffffffffU, [14] = 0xffffffffU,
		[15] = 0xffffffffU, [16] = 0x00000fffU,
	};
	static const u32 v4_l2[18] = {
		[0] = 0x00002492U, [1] = 0x80000000U, [2] = 0x2100e0c0U,
		[3] = 0x00000001U, [6] = 0xf0000000U, [7] = 0xfffff00fU,
		[8] = 0xffffffffU, [9] = 0x00000fffU,
	};
	static const u32 v6_l2[18] = {
		[0] = 0xdb6db6dbU, [1] = 0x60036db6U, [2] = 0xe0c0a080U,
		[3] = 0x61412100U, [4] = 0xe1c1a181U, [5] = 0x62422201U,
		[6] = 0x00000002U, [7] = 0xfffffff0U, [8] = 0xffffffffU,
		[9] = 0xffffffffU, [10] = 0xffffffffU, [11] = 0xffffffffU,
		[12] = 0xffffffffU, [13] = 0xffffffffU, [14] = 0xffffffffU,
		[15] = 0x00000fffU,
	};
	u32 zeros[18] = { 0 };
	u32 row[18];
	int i, k, ret;

	for (i = 0; i < ZX_PP_HASH_SIZE; i++) {
		ret = zx_pp_cla_write_hash(eth, i, zeros);
		if (ret)
			return ret;
		ret = zx_pp_cla_write(eth, 29, i, zeros, 1);
		if (ret)
			return ret;
		ret = zx_pp_cla_write(eth, 30, i, zeros, 1);
		if (ret)
			return ret;
	}

	for (i = 0; i < ZX_PP_STAT_SLOTS; i++) {
		ret = zx_pp_cla_write(eth, 28, i, zeros, 2);
		if (ret)
			return ret;
	}

	for (i = 0; i < 128; i++) {
		ret = zx_pp_cla_write(eth, 1, i, zeros, 18);
		if (ret)
			return ret;
	}

	for (k = 1; k <= 11; k++) {
		u32 base = (u32)k * 8U;

		memcpy(row, v4_l2, sizeof(row));
		row[17] = 0x00000000U;
		ret = zx_pp_cla_write(eth, 1, base + 4U, row, 18);
		if (ret)
			return ret;
		row[17] = 0x00000800U;
		ret = zx_pp_cla_write(eth, 1, base + 5U, row, 18);
		if (ret)
			return ret;

		memcpy(row, v6_l2, sizeof(row));
		row[17] = 0x00000400U;
		ret = zx_pp_cla_write(eth, 1, base + 6U, row, 18);
		if (ret)
			return ret;
		row[17] = 0x00000c00U;
		ret = zx_pp_cla_write(eth, 1, base + 7U, row, 18);
		if (ret)
			return ret;
	}

	memcpy(row, v4_l3, sizeof(row));
	row[17] = 0x00000000U;
	ret = zx_pp_cla_write(eth, 1, 0x58U, row, 18);
	if (ret)
		return ret;
	row[17] = 0x00000800U;
	ret = zx_pp_cla_write(eth, 1, 0x59U, row, 18);
	if (ret)
		return ret;

	memcpy(row, v6_l3, sizeof(row));
	row[17] = 0x00000400U;
	ret = zx_pp_cla_write(eth, 1, 0x62U, row, 18);
	if (ret)
		return ret;
	row[17] = 0x00000c00U;
	ret = zx_pp_cla_write(eth, 1, 0x63U, row, 18);
	if (ret)
		return ret;

	memset(row, 0, sizeof(row));
	row[4] = 0x00040000U;
	for (k = 0; k < 16; k++) {
		ret = zx_pp_cla_write(eth, 0, k, row, 18);
		if (ret)
			return ret;
	}

	/* Default no-op OPC flow_id=0 in UOPC and DOPC */
	for (k = 0; k < 2; k++) {
		ret = zx_pp_opc_write(eth, k, 3, 0, 0x00810000U, 0, 0);
		if (ret)
			return ret;
		ret = zx_pp_opc_write(eth, k, 0, 0, 0xf0000000U, 0x000000ffU, 0);
		if (ret)
			return ret;
	}

	return 0;
}

static int zx_pp_set_extra_index_active(struct zx_eth *eth, bool active)
{
	u32 row[18];
	int k, ret;

	for (k = 0; k < 16; k++) {
		memset(row, 0, sizeof(row));
		if (active && k < 14) {
			u32 b = (u32)k * 8U;

			row[0] = ((b + 3U) << 24) | ((b + 2U) << 16) |
				 ((b + 1U) << 8) | b;
			row[1] = ((b + 7U) << 24) | ((b + 6U) << 16) |
				 ((b + 5U) << 8) | (b + 4U);
			row[2] = row[0] | 0x80808080U;
			row[3] = row[1] | 0x80808080U;

			if (k == 0 || k == 13)
				row[4] = 0x00140000U;
			else if (k == 11)
				row[4] = 0x0014f3f3U;
			else if (k == 12)
				row[4] = 0x0014fcfcU;
			else
				row[4] = 0x0014f0f0U;
		} else {
			row[4] = 0x00040000U;
		}
		ret = zx_pp_cla_write(eth, 0, k, row, 18);
		if (ret)
			return ret;
	}

	return 0;
}

static void zx_pp_sync_cla_mode_locked(struct zx_pp_offload *offload)
{
	struct zx_eth *eth = offload->eth;
	u32 tcp_mask = offload->orig_ttl_cfg & 0x03f0U;
	u32 ttl_cfg;
	u32 cfg0;

	if (!tcp_mask)
		tcp_mask = 0x0070U;
	ttl_cfg = (offload->orig_ttl_cfg & ~0x03ffU) | tcp_mask | 0x5U;

	pp_w(eth, PP_CLA_LOCAL_IPV4, offload->local_ipv4);

	if (!offload->enabled || offload->flows_active == 0) {
		if (offload->hw_cla_active) {
			zx_pp_set_extra_index_active(eth, false);
			pp_w(eth, PP_CLA_CFG2, offload->orig_cla_cfg2);
			offload->hw_cla_active = false;
		}
		pp_w(eth, PP_CLA_TTL_CFG, ttl_cfg);
		pp_w(eth, 0x04094U, 1U);
		pp_w(eth, PP_CLA_OUTSPACE, 3U);
		pp_w(eth, PP_CLA_OTH_IDX, 0x0000372dU);
		pp_w(eth, PP_CLA_RCL_OTH_IDX, 0x0000372cU);
		pp_w(eth, PP_CLA_CFG0, offload->orig_cla_cfg0);
		sw_w(eth, 0x00230, 0x800U);
		return;
	}

	if (!offload->hw_cla_active) {
		zx_pp_set_extra_index_active(eth, true);
		pp_w(eth, PP_CLA_CFG2, 0x7fff479eU);
		pp_w(eth, PP_CLA_TTL_CFG, ttl_cfg);
		pp_w(eth, 0x04094U, 1U);
		pp_w(eth, PP_CLA_OTH_IDX, 0x0000372dU);
		pp_w(eth, PP_CLA_RCL_OTH_IDX, 0x0000372cU);
		pp_w(eth, PP_CLA_OUTSPACE, 3U);
		sw_w(eth, 0x00230, 0U);
		offload->hw_cla_active = true;
	}

	cfg0 = offload->orig_cla_cfg0;
	cfg0 &= ~(BIT(15) | BIT(7) | BIT(3) | BIT(1) | BIT(0));
	cfg0 |= BIT(17) | BIT(16) | BIT(13) | BIT(12) | BIT(11) | (1U << 4);
	if (offload->dn_flows_active > 0)
		cfg0 &= ~BIT(14);
	else
		cfg0 |= BIT(14);
	pp_w(eth, PP_CLA_CFG0, cfg0);
}

static struct zx_pp_flow_entry *
zx_pp_flow_lookup(struct zx_pp_offload *offload, unsigned long cookie)
{
	struct zx_pp_flow_entry *entry;

	hash_for_each_possible(offload->flow_ht, entry, hnode, cookie) {
		if (entry->cookie == cookie)
			return entry;
	}
	return NULL;
}

static void zx_pp_flow_remove_locked(struct zx_pp_offload *offload,
				     struct zx_pp_flow_entry *entry)
{
	u32 zeros[18] = { 0 };
	u32 sta[2] = { 0, 0 };
	int i;

	if (entry->in_up_wifi_ht) {
		hlist_del_rcu(&entry->up_wifi_hnode);
		entry->in_up_wifi_ht = false;
		atomic_dec(&offload->up_wifi_flows);
	}

	zx_pp_cla_write_hash(offload->eth, entry->hash_addr, zeros);
	if (!zx_pp_cla_read(offload->eth, 28, entry->stat_idx, sta, 2)) {
		entry->total_bytes += sta[0];
		offload->hw_bytes_total += sta[0];
	}
	zx_pp_cla_write(offload->eth, 28, entry->stat_idx, zeros, 2);
	zx_pp_cla_write(offload->eth, 29, entry->hash_addr, zeros, 1);
	zx_pp_cla_write(offload->eth, 30, entry->hash_addr, zeros, 1);

	zx_pp_flow_op_release(offload, entry->dir, entry->flow_id,
			      entry->has_vlan_op);
	if (!entry->is_bridge) {
		zx_pp_nh_release(offload, entry->dir, entry->nh_idx);
		zx_pp_egress_ctx_release(offload, entry->smac_idx);
		for (i = 0; i < ARRAY_SIZE(entry->rx_mac_slot); i++)
			zx_pp_rx_mac_release(offload, entry->rx_mac_slot[i]);
	}

	clear_bit(entry->hash_addr, offload->hash_used);
	hash_del(&entry->hnode);
	list_del(&entry->list);
	if (entry->dir == ZX_PP_DIR_DN && offload->dn_flows_active > 0)
		offload->dn_flows_active--;
	offload->flows_active--;
	offload->flows_deleted++;
	kfree_rcu(entry, rcu);
	zx_pp_sync_cla_mode_locked(offload);
}

static bool zx_pp_is_wifi_netdev(const struct net_device *dev)
{
	const struct wireless_dev *wdev;

	if (!dev)
		return false;
	wdev = READ_ONCE(dev->ieee80211_ptr);
	if (!wdev)
		return false;
	return wdev->iftype == NL80211_IFTYPE_AP ||
	       wdev->iftype == NL80211_IFTYPE_AP_VLAN;
}

static bool zx_pp_wifi_prefers_chan1(const struct net_device *dev)
{
	const struct wireless_dev *wdev = READ_ONCE(dev->ieee80211_ptr);

	if (wdev && wdev->wiphy && strchr(wiphy_name(wdev->wiphy), '1'))
		return true;
	return strncmp(dev->name, "phy1", 4) == 0 ||
	       strncmp(dev->name, "wlan1", 5) == 0;
}

static int zx_pp_wifi_find_slot_locked(struct zx_pp_offload *offload,
				       const struct net_device *dev)
{
	int i;

	for (i = 0; i < ZX_IDM_WIFI_SLOTS; i++) {
		if (offload->wifi_slots[i].used &&
		    offload->wifi_slots[i].ifindex == dev->ifindex)
			return i;
	}
	return -1;
}

static unsigned int zx_pp_wifi_ingress(void *priv, struct sk_buff *skb,
				       const struct nf_hook_state *state);

static void zx_pp_wifi_ensure_hook_locked(struct zx_pp_offload *offload,
					  struct zx_pp_wifi_slot *ws,
					  struct net_device *dev)
{
	int err;

	ws->dev = dev;
	if (ws->hook_registered || !dev)
		return;

	memset(&ws->ingress_hook, 0, sizeof(ws->ingress_hook));
	ws->ingress_hook.hook = zx_pp_wifi_ingress;
	ws->ingress_hook.pf = NFPROTO_NETDEV;
	ws->ingress_hook.hooknum = NF_NETDEV_INGRESS;
	ws->ingress_hook.priority = -300;
	ws->ingress_hook.dev = dev;
	ws->ingress_hook.priv = offload;

	err = nf_register_net_hook(&init_net, &ws->ingress_hook);
	if (err)
		dev_warn_ratelimited(offload->eth->dev,
				     "failed to register ingress hook on %s: %d\n",
				     dev->name, err);
	else
		ws->hook_registered = true;
}

static int zx_pp_wifi_alloc_slot_locked(struct zx_pp_offload *offload,
					struct net_device *dev, bool indr_bind)
{
	int slot = zx_pp_wifi_find_slot_locked(offload, dev);
	int start, end, i;

	if (slot >= 0) {
		struct zx_pp_wifi_slot *ws = &offload->wifi_slots[slot];

		strscpy(ws->name, dev->name, IFNAMSIZ);
		if (indr_bind)
			ws->indr_bound = true;
		zx279131_idm_set_wifi_dev(offload->eth, slot, dev);
		zx_pp_wifi_ensure_hook_locked(offload, ws, dev);
		return slot;
	}

	if (zx_pp_wifi_prefers_chan1(dev)) {
		start = 8;
		end = 16;
	} else {
		start = 0;
		end = 8;
	}

	for (i = start; i < end; i++) {
		if (!offload->wifi_slots[i].used) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		for (i = 0; i < ZX_IDM_WIFI_SLOTS; i++) {
			if (!offload->wifi_slots[i].used) {
				slot = i;
				break;
			}
		}
	}
	if (slot < 0)
		return -ENOSPC;

	offload->wifi_slots[slot].used = true;
	offload->wifi_slots[slot].indr_bound = indr_bind;
	offload->wifi_slots[slot].ifindex = dev->ifindex;
	strscpy(offload->wifi_slots[slot].name, dev->name, IFNAMSIZ);
	zx279131_idm_set_wifi_dev(offload->eth, slot, dev);
	zx_pp_wifi_ensure_hook_locked(offload, &offload->wifi_slots[slot], dev);
	return slot;
}

static bool zx_pp_wifi_release_ifindex_locked(struct zx_pp_offload *offload,
					      int ifindex)
{
	bool released = false;
	int i;

	for (i = 0; i < ZX_IDM_WIFI_SLOTS; i++) {
		struct zx_pp_wifi_slot *ws = &offload->wifi_slots[i];

		if (ws->used && ws->ifindex == ifindex) {
			zx279131_idm_set_wifi_dev(offload->eth, i, NULL);
			if (ws->hook_registered) {
				nf_unregister_net_hook(&init_net,
						       &ws->ingress_hook);
				ws->hook_registered = false;
			}
			memset(ws, 0, sizeof(*ws));
			released = true;
		}
	}
	return released;
}

static u32 zx_pp_up_wifi_hash4(int ifindex, u8 proto, __be32 sip, __be32 dip,
			       __be16 sport, __be16 dport)
{
	u32 key[4] = {
		(u32)ifindex,
		(__force u32)sip,
		(__force u32)dip,
		((u32)proto << 24) ^ ((__force u16)sport << 16) ^ (__force u16)dport,
	};

	return jhash2(key, ARRAY_SIZE(key), 0x279131U);
}

static u32 zx_pp_up_wifi_hash6(int ifindex, u8 proto,
			       const struct in6_addr *sip,
			       const struct in6_addr *dip,
			       __be16 sport, __be16 dport)
{
	u32 a = jhash2((const u32 *)sip->s6_addr32, 4, (u32)ifindex);
	u32 b = jhash2((const u32 *)dip->s6_addr32, 4, (u32)proto);
	u32 c = ((u32)(__force u16)sport << 16) | (__force u16)dport;

	return jhash_3words(a, b, c, 0x279131U);
}

static int zx_pp_map_in_port(struct zx_eth *eth, const struct net_device *dev,
			     u8 *port_out)
{
	const struct zx279131_pon_pp_ops *ops;
	int i;

	if (!dev)
		return -ENODEV;

	for (i = 0; i < ZX_NR_PORTS; i++) {
		if (eth->ports[i] && eth->ports[i]->ndev == dev) {
			*port_out = i;
			return 0;
		}
	}

	rcu_read_lock();
	ops = rcu_dereference(eth->pon_ops);
	if (ops && ops->is_pon_netdev && ops->is_pon_netdev(eth->pon_priv, dev)) {
		rcu_read_unlock();
		*port_out = ZX_PP_PORT_PON_IN;
		return 0;
	}
	rcu_read_unlock();

	return -EOPNOTSUPP;
}

static int zx_pp_map_out_port(struct zx_eth *eth, const struct net_device *dev,
			      u8 *port_out)
{
	const struct zx279131_pon_pp_ops *ops;
	int i;

	if (!dev)
		return -ENODEV;

	for (i = 0; i < ZX_NR_PORTS; i++) {
		if (eth->ports[i] && eth->ports[i]->ndev == dev) {
			*port_out = i;
			return 0;
		}
	}

	rcu_read_lock();
	ops = rcu_dereference(eth->pon_ops);
	if (ops && ops->is_pon_netdev && ops->is_pon_netdev(eth->pon_priv, dev)) {
		rcu_read_unlock();
		*port_out = 7;
		return 0;
	}
	rcu_read_unlock();

	return -EOPNOTSUPP;
}

static bool zx_pp_ipv6_is_full_mask(const struct in6_addr *a)
{
	return (a->s6_addr32[0] & a->s6_addr32[1] &
		a->s6_addr32[2] & a->s6_addr32[3]) == htonl(0xffffffffU);
}

static void zx_pp_get_router_rx_mac(const struct net_device *indev,
				    u8 mac_out[ETH_ALEN])
{
	struct net_device *upper;

	eth_zero_addr(mac_out);
	if (!indev)
		return;

	rcu_read_lock();
	if (netif_is_bridge_port(indev)) {
		upper = netdev_master_upper_dev_get_rcu((struct net_device *)indev);
		if (upper) {
			ether_addr_copy(mac_out, upper->dev_addr);
			rcu_read_unlock();
			return;
		}
	}
	ether_addr_copy(mac_out, indev->dev_addr);
	rcu_read_unlock();
}

static int zx_pp_map_wifi_port(struct zx_pp_offload *offload,
			       struct net_device *dev, u8 *port_out)
{
	int slot;

	if (!offload->eth->idm_ready || !zx_pp_is_wifi_netdev(dev))
		return -EOPNOTSUPP;

	mutex_lock(&offload->lock);
	slot = zx_pp_wifi_alloc_slot_locked(offload, dev, false);
	mutex_unlock(&offload->lock);
	if (slot < 0)
		return slot;

	*port_out = 0x10U + (u8)slot;
	return 0;
}

static int zx_pp_flow_replace(struct zx_pp_offload *offload,
			      struct zx_pp_block_ctx *ctx,
			      struct flow_cls_offload *cls_flow)
{
	bool is_bridge = ctx->is_bridge;
	struct zx_eth *eth = offload->eth;
	struct flow_rule *rule = flow_cls_offload_flow_rule(cls_flow);
	struct netlink_ext_ack *extack = cls_flow->common.extack;
	const struct flow_offload_tuple *tuple;
	struct net_device *indev = NULL, *outdev = NULL;
	struct flow_match_basic basic;
	struct flow_match_ports ports;
	struct flow_match_ipv4_addrs v4;
	struct flow_match_ipv6_addrs v6;
	struct flow_match_eth_addrs eth_m;
	struct flow_action_entry *act;
	const struct zx279131_pon_pp_ops *pon_ops;
	struct zx_pp_flow_entry *entry = NULL;

	u8 eth_buf[16] = { 0 };
	u8 ip4_buf[20] = { 0 };
	u8 l4_buf[8] = { 0 };
	u8 router_mac[ETH_ALEN] = { 0 };
	u8 match_dmac[ETH_ALEN] = { 0 };
	bool has_eth_match = false;
	bool has_dmac_mangle = false, has_smac_mangle = false;
	bool is_ipv6 = false;
	bool rx_vlan = false, cur_vlan = false;
	u16 rx_vid = 0, cur_vid = 0;
	u8 cur_pcp = 0;
	bool rx_pppoe = false, tx_pppoe = false;
	u16 rx_pppoe_sid = 0, tx_pppoe_sid = 0;
	u8 in_port = 0, out_port = 0, dir = 0, rule_idx = 0;
	u16 gem_id = 0, gem_field = 0;
	u8 tcont_idx = 0;
	bool snat_sip_en = false, dnat_dip_en = false;
	bool new_sport_en = false, new_dport_en = false;
	u32 orig_sip4 = 0, orig_dip4 = 0, new_sip4 = 0, new_dip4 = 0;
	u16 orig_sport = 0, orig_dport = 0, new_sport = 0, new_dport = 0;
	u32 tcont_field = 0, queue_field = 0;
	u8 smac_idx = 0;
	u16 nh_idx = 0, flow_id = 0, vlan_idx = 0, hash_addr = 0, stat_idx = 0;
	s8 rx_mac_slot0 = -1, rx_mac_slot1 = -1;
	int delta_bytes;
	u32 len_code;
	u32 w[18] = { 0 };
	int i, ret;

	if (!flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_BASIC) ||
	    !flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_PORTS))
		return -EOPNOTSUPP;

	if (flow_rule_match_has_control_flags(rule, extack))
		return -EOPNOTSUPP;

	if (flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_ENC_KEYID) ||
	    flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_ENC_IPV4_ADDRS) ||
	    flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_ENC_IPV6_ADDRS) ||
	    flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_ENC_PORTS))
		return -EOPNOTSUPP;

	flow_rule_match_basic(rule, &basic);
	if (basic.mask->n_proto != htons(0xffff) ||
	    basic.mask->ip_proto != 0xffU)
		return -EOPNOTSUPP;

	if (basic.key->ip_proto != IPPROTO_TCP &&
	    basic.key->ip_proto != IPPROTO_UDP)
		return -EOPNOTSUPP;

	if (basic.key->n_proto == htons(ETH_P_IP)) {
		if (!flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_IPV4_ADDRS))
			return -EOPNOTSUPP;
		flow_rule_match_ipv4_addrs(rule, &v4);
		if (v4.mask->src != htonl(0xffffffffU) ||
		    v4.mask->dst != htonl(0xffffffffU))
			return -EOPNOTSUPP;
		memcpy(ip4_buf + 12, &v4.key->src, 4);
		memcpy(ip4_buf + 16, &v4.key->dst, 4);
		orig_sip4 = ntohl(v4.key->src);
		orig_dip4 = ntohl(v4.key->dst);
		new_sip4 = orig_sip4;
		new_dip4 = orig_dip4;
	} else if (basic.key->n_proto == htons(ETH_P_IPV6)) {
		if (!flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_IPV6_ADDRS))
			return -EOPNOTSUPP;
		flow_rule_match_ipv6_addrs(rule, &v6);
		if (!zx_pp_ipv6_is_full_mask(&v6.mask->src) ||
		    !zx_pp_ipv6_is_full_mask(&v6.mask->dst))
			return -EOPNOTSUPP;
		is_ipv6 = true;
	} else {
		return -EOPNOTSUPP;
	}

	flow_rule_match_ports(rule, &ports);
	if (ports.mask->src != htons(0xffff) ||
	    ports.mask->dst != htons(0xffff))
		return -EOPNOTSUPP;
	memcpy(l4_buf + 0, &ports.key->src, 2);
	memcpy(l4_buf + 2, &ports.key->dst, 2);
	orig_sport = ntohs(ports.key->src);
	orig_dport = ntohs(ports.key->dst);

	if (flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_ETH_ADDRS)) {
		flow_rule_match_eth_addrs(rule, &eth_m);
		if (!is_zero_ether_addr(eth_m.mask->dst)) {
			has_eth_match = true;
			ether_addr_copy(match_dmac, eth_m.key->dst);
		}
		if (is_bridge) {
			ether_addr_copy(eth_buf + 0, eth_m.key->dst);
			ether_addr_copy(eth_buf + 6, eth_m.key->src);
		}
	}

	tuple = (const struct flow_offload_tuple *)cls_flow->cookie;
	if (!tuple)
		return -EOPNOTSUPP;

	if (ctx->is_indr && tuple->iifidx != ctx->ifindex)
		return -EOPNOTSUPP;

	indev = dev_get_by_index(&init_net, tuple->iifidx);
	if (!indev)
		return -EOPNOTSUPP;

	if (!ctx->is_indr && zx_pp_is_wifi_netdev(indev)) {
		ret = -EOPNOTSUPP;
		goto out_put_in;
	}

	ret = zx_pp_map_in_port(eth, indev, &in_port);
	if (ret == -EOPNOTSUPP && ctx->is_indr)
		ret = zx_pp_map_wifi_port(offload, indev, &in_port);
	if (ret)
		goto out_put_in;

	for (i = 0; i < tuple->encap_num; i++) {
		if (tuple->encap[i].proto == htons(ETH_P_PPP_SES)) {
			if (rx_pppoe) {
				ret = -EOPNOTSUPP;
				goto out_put_in;
			}
			rx_pppoe = true;
			rx_pppoe_sid = tuple->encap[i].id;
		} else if (tuple->encap[i].proto == htons(ETH_P_8021Q)) {
			if (tuple->in_vlan_ingress & BIT(i))
				continue;
			if (rx_vlan) {
				ret = -EOPNOTSUPP;
				goto out_put_in;
			}
			rx_vlan = true;
			rx_vid = tuple->encap[i].id;
		} else {
			ret = -EOPNOTSUPP;
			goto out_put_in;
		}
	}

	cur_vlan = rx_vlan;
	cur_vid = rx_vid;

	flow_action_for_each(i, act, &rule->action) {
		switch (act->id) {
		case FLOW_ACTION_MANGLE: {
			u32 off = act->mangle.offset;
			u32 *p;

			switch (act->mangle.htype) {
			case FLOW_ACT_MANGLE_HDR_TYPE_ETH:
				if (is_bridge || off > 12 || (off & 3U)) {
					ret = -EOPNOTSUPP;
					goto out_put_in;
				}
				p = (u32 *)(eth_buf + off);
				*p = (*p & act->mangle.mask) |
				     (act->mangle.val & ~act->mangle.mask);
				if (off < 6)
					has_dmac_mangle = true;
				if (off >= 4)
					has_smac_mangle = true;
				break;
			case FLOW_ACT_MANGLE_HDR_TYPE_IP4:
				if (is_bridge || is_ipv6 ||
				    (off != 12 && off != 16)) {
					ret = -EOPNOTSUPP;
					goto out_put_in;
				}
				p = (u32 *)(ip4_buf + off);
				*p = (*p & act->mangle.mask) |
				     (act->mangle.val & ~act->mangle.mask);
				if (off == 12)
					snat_sip_en = true;
				else
					dnat_dip_en = true;
				break;
			case FLOW_ACT_MANGLE_HDR_TYPE_TCP:
			case FLOW_ACT_MANGLE_HDR_TYPE_UDP:
				if (is_bridge || off != 0) {
					ret = -EOPNOTSUPP;
					goto out_put_in;
				}
				p = (u32 *)(l4_buf + 0);
				*p = (*p & act->mangle.mask) |
				     (act->mangle.val & ~act->mangle.mask);
				if ((act->mangle.mask &
				     (__force u32)htonl(0xffff0000U)) !=
				    (__force u32)htonl(0xffff0000U))
					new_sport_en = true;
				if ((act->mangle.mask &
				     (__force u32)htonl(0x0000ffffU)) !=
				    (__force u32)htonl(0x0000ffffU))
					new_dport_en = true;
				break;
			case FLOW_ACT_MANGLE_HDR_TYPE_IP6:
			default:
				ret = -EOPNOTSUPP;
				goto out_put_in;
			}
			break;
		}
		case FLOW_ACTION_VLAN_POP:
			if (!cur_vlan) {
				ret = -EOPNOTSUPP;
				goto out_put_in;
			}
			cur_vlan = false;
			cur_vid = 0;
			cur_pcp = 0;
			break;
		case FLOW_ACTION_VLAN_PUSH:
			if (cur_vlan || act->vlan.proto != htons(ETH_P_8021Q)) {
				ret = -EOPNOTSUPP;
				goto out_put_in;
			}
			cur_vlan = true;
			cur_vid = act->vlan.vid;
			cur_pcp = act->vlan.prio & 0x7U;
			break;
		case FLOW_ACTION_PPPOE_PUSH:
			if (is_bridge || rx_pppoe || tx_pppoe) {
				ret = -EOPNOTSUPP;
				goto out_put_in;
			}
			tx_pppoe = true;
			tx_pppoe_sid = act->pppoe.sid;
			break;
		case FLOW_ACTION_REDIRECT:
			outdev = act->dev;
			break;
		case FLOW_ACTION_CSUM:
			break;
		default:
			ret = -EOPNOTSUPP;
			goto out_put_in;
		}
	}

	if (!outdev) {
		ret = -EOPNOTSUPP;
		goto out_put_in;
	}

	ret = zx_pp_map_out_port(eth, outdev, &out_port);
	if (ret == -EOPNOTSUPP)
		ret = zx_pp_map_wifi_port(offload, outdev, &out_port);
	if (ret)
		goto out_put_in;

	if (is_bridge && in_port == out_port &&
	    cur_vlan == rx_vlan && (!cur_vlan || cur_vid == rx_vid)) {
		ret = -EOPNOTSUPP;
		goto out_put_in;
	}

	if (!is_bridge) {
		if (!has_dmac_mangle || !has_smac_mangle ||
		    is_zero_ether_addr(eth_buf + 0) ||
		    is_zero_ether_addr(eth_buf + 6)) {
			ret = -EOPNOTSUPP;
			goto out_put_in;
		}
		if (!is_ipv6) {
			new_sip4 = ntohl(*(__be32 *)(ip4_buf + 12));
			new_dip4 = ntohl(*(__be32 *)(ip4_buf + 16));
			if (new_sip4 == orig_sip4)
				snat_sip_en = false;
			if (new_dip4 == orig_dip4)
				dnat_dip_en = false;
		}
		new_sport = ntohs(*(__be16 *)(l4_buf + 0));
		new_dport = ntohs(*(__be16 *)(l4_buf + 2));
		if (new_sport == orig_sport)
			new_sport_en = false;
		if (new_dport == orig_dport)
			new_dport_en = false;
		zx_pp_get_router_rx_mac(indev, router_mac);
		if (rx_vlan && !has_eth_match) {
			struct net_device *vdev;

			rcu_read_lock();
			vdev = __vlan_find_dev_deep_rcu(indev,
							htons(ETH_P_8021Q),
							rx_vid);
			if (vdev) {
				has_eth_match = true;
				ether_addr_copy(match_dmac, vdev->dev_addr);
			}
			rcu_read_unlock();
		}
	} else if (rx_pppoe || tx_pppoe || snat_sip_en || dnat_dip_en ||
		   new_sport_en || new_dport_en) {
		ret = -EOPNOTSUPP;
		goto out_put_in;
	}

	if (out_port == 7 &&
	    (in_port < 4 || (in_port >= 0x10U && in_port <= 0x1fU))) {
		bool ok = false;

		dir = ZX_PP_DIR_UP;
		rcu_read_lock();
		pon_ops = rcu_dereference(eth->pon_ops);
		if (pon_ops && pon_ops->lookup_offload_bearer)
			ok = pon_ops->lookup_offload_bearer(eth->pon_priv,
							    cur_vlan ? cur_vid : 0xffffU,
							    cur_vlan ? cur_pcp : 0,
							    &tcont_idx, &gem_id);
		rcu_read_unlock();
		if (!ok) {
			ret = -EOPNOTSUPP;
			goto out_put_in;
		}
		gem_field = gem_id;
	} else if (in_port == ZX_PP_PORT_PON_IN &&
		   (out_port < 4 || (out_port >= 0x10U && out_port <= 0x1fU))) {
		dir = ZX_PP_DIR_DN;
		gem_id = (out_port < 4) ? (0x21U + out_port) : (0x20U | out_port);
		gem_field = gem_id;
		tcont_idx = 0;
	} else {
		/* Leave UNI<->UNI flows on kernel software offload without stalling USCH. */
		ret = -EOPNOTSUPP;
		goto out_put_in;
	}

	if (!is_bridge) {
		rule_idx = is_ipv6 ? ZX_PP_RULE_L3_V6 : ZX_PP_RULE_L3_V4;
	} else {
		u8 ext_idx = (in_port < 4) ? (in_port + 1U) :
			     (in_port >= 0x18U) ? 9U : 8U;

		rule_idx = is_ipv6 ? ((4U * ext_idx) + 3U) :
				     ((4U * ext_idx) + 2U);
	}

	delta_bytes = (tx_pppoe ? 8 : 0) - (rx_pppoe ? 8 : 0) +
		      ((!rx_vlan && cur_vlan) ? 4 : 0) -
		      ((rx_vlan && !cur_vlan) ? 4 : 0);
	if (delta_bytes > 0)
		len_code = ((u32)delta_bytes >> 2) & 0x7U;
	else if (delta_bytes < 0)
		len_code = 0x8U | (((u32)(-delta_bytes) >> 2) & 0x7U);
	else
		len_code = 0U;

	entry = kzalloc(sizeof(*entry), GFP_KERNEL);
	if (!entry) {
		ret = -ENOMEM;
		goto out_put_in;
	}
	entry->rx_mac_slot[0] = -1;
	entry->rx_mac_slot[1] = -1;

	mutex_lock(&offload->lock);

	if (!offload->enabled) {
		ret = -EOPNOTSUPP;
		goto out_unlock;
	}

	if (zx_pp_flow_lookup(offload, cls_flow->cookie)) {
		mutex_unlock(&offload->lock);
		kfree(entry);
		ret = 0;
		goto out_put_in;
	}

	if (!is_bridge) {
		ret = zx_pp_egress_ctx_acquire(offload, eth_buf + 6,
					       snat_sip_en, new_sip4,
					       tx_pppoe, tx_pppoe_sid,
					       &smac_idx);
		if (ret)
			goto out_unlock;

		rx_mac_slot0 = zx_pp_rx_mac_acquire(offload, router_mac);
		if (has_eth_match)
			rx_mac_slot1 = zx_pp_rx_mac_acquire(offload, match_dmac);

		ret = zx_pp_nh_acquire(offload, dir, eth_buf + 0,
				       dnat_dip_en ? new_dip4 : 0U,
				       &nh_idx);
		if (ret)
			goto err_rel_smac;
	}

	ret = zx_pp_flow_op_acquire(offload, dir, rx_vlan, cur_vlan,
				    rx_pppoe, tx_pppoe, is_ipv6,
				    cur_vid, cur_pcp, &flow_id, &vlan_idx);
	if (ret)
		goto err_rel_nh;

	tcont_field = (dir == ZX_PP_DIR_UP) ? ((u32)tcont_idx & 0x1fU) : 0U;
	queue_field = (dir == ZX_PP_DIR_UP) ? ((u32)cur_pcp & 0x7U) : 0U;
	{
		u32 dev_mtu = READ_ONCE(outdev->mtu);
		u32 l3_mtu = (tx_pppoe && dev_mtu > 8U) ? (dev_mtu - 8U) : dev_mtu;
		u32 flow_mtu = clamp_t(u32, l3_mtu, 576U, ZX_PP_MTU_VALUE);

		w[0] = BIT(30) | (((u32)gem_field & 0xffffU) << 14) |
		       (tcont_field << 9) | 0x84U |
		       ((queue_field & 0x7U) << 4);
		w[1] = ((queue_field & 0x1U) << 31) | 0x38008000U |
		       (len_code << 23) | (rx_pppoe ? BIT(22) : 0U) |
		       (new_sport_en ? BIT(14) : 0U) |
		       (snat_sip_en ? BIT(13) : 0U) |
		       (dnat_dip_en ? BIT(12) : 0U) |
		       (!is_bridge ? (BIT(11) | BIT(10)) : 0U) |
		       ((u32)flow_id & 0x3ffU);
		w[2] = 0x04040004U | (rx_pppoe ? BIT(20) : 0U) |
		       (!is_bridge ? (flow_mtu << 4) : 0U) |
		       ((queue_field >> 1) & 0x3U);
	}

	if (!is_ipv6) {
		zx_pp_set_bits(w, 110, basic.key->ip_proto, 8);
		zx_pp_set_bits(w, 126, orig_sip4 >> 16, 16);
		zx_pp_set_bits(w, 142, orig_sip4 & 0xffffU, 16);
		zx_pp_set_bits(w, 158, orig_dip4 >> 16, 16);
		zx_pp_set_bits(w, 174, orig_dip4 & 0xffffU, 16);
		zx_pp_set_bits(w, 190, orig_sport, 16);
		zx_pp_set_bits(w, 206, orig_dport, 16);
	} else {
		zx_pp_set_bits(w, 118, basic.key->ip_proto, 8);
		for (i = 0; i < 8; i++) {
			zx_pp_set_bits(w, 126 + (i * 16),
				       ntohs(v6.key->src.s6_addr16[i]), 16);
			zx_pp_set_bits(w, 254 + (i * 16),
				       ntohs(v6.key->dst.s6_addr16[i]), 16);
		}
		zx_pp_set_bits(w, 382, orig_sport, 16);
		zx_pp_set_bits(w, 398, orig_dport, 16);
	}

	w[14] = (((u32)(dir ? 0x80U : 0U) | (rule_idx & 0x7fU)) << 16);

	ret = zx_pp_alloc_hash_addr(offload, w, &hash_addr);
	if (ret)
		goto err_rel_flow;

	stat_idx = hash_addr + 1U;
	w[15] = (((u32)smac_idx & 0xfU) << 27) |
		(((u32)nh_idx & 0x1ffU) << 18) |
		((new_sport_en ? (u32)new_sport : 0U) << 2);
	w[16] = BIT(31) | (((u32)stat_idx & 0x7ffU) << 20) |
		((new_dport_en ? (u32)new_dport : 0U) << 4) |
		(is_bridge ? 0x3U : (new_dport_en ? 0xfU : 0x7U));
	w[17] = 1U;

	{
		u32 zeros[2] = { 0, 0 };

		zx_pp_cla_write(eth, 28, stat_idx, zeros, 2);
		zx_pp_cla_write(eth, 29, hash_addr, zeros, 1);
		zx_pp_cla_write(eth, 30, hash_addr, zeros, 1);
	}

	ret = zx_pp_cla_write_hash(eth, hash_addr, w);
	if (ret)
		goto err_free_hash;

	entry->cookie = cls_flow->cookie;
	entry->block = ctx->block;
	entry->hash_addr = hash_addr;
	entry->stat_idx = stat_idx;
	entry->flow_id = flow_id;
	entry->nh_idx = nh_idx;
	entry->vlan_idx = vlan_idx;
	entry->dir = dir;
	entry->rule_idx = rule_idx;
	entry->in_port = in_port;
	entry->out_port = out_port;
	entry->tcont_idx = (out_port == 7) ? tcont_idx : 0U;
	entry->gem_id = gem_field;
	entry->smac_idx = smac_idx;
	entry->rx_mac_slot[0] = rx_mac_slot0;
	entry->rx_mac_slot[1] = rx_mac_slot1;
	entry->is_bridge = is_bridge;
	entry->is_ipv6 = is_ipv6;
	entry->is_wifi_in = ctx->is_indr && (in_port >= 0x10U && in_port <= 0x1fU);
	entry->rx_vlan = rx_vlan;
	entry->tx_vlan = cur_vlan;
	entry->rx_pppoe = rx_pppoe;
	entry->tx_pppoe = tx_pppoe;
	entry->has_vlan_op = (rx_vlan || cur_vlan);
	entry->rx_vid = rx_vid;
	entry->tx_vid = cur_vid;
	entry->tx_pcp = cur_pcp;
	entry->pppoe_sid = tx_pppoe ? tx_pppoe_sid : rx_pppoe_sid;
	entry->in_ifindex = indev->ifindex;
	entry->out_ifindex = outdev->ifindex;
	entry->last_used = jiffies;

	if (entry->dir == ZX_PP_DIR_UP && !entry->is_bridge &&
	    entry->is_wifi_in) {
		u32 ukey;

		entry->wifi_chan = ((in_port - 0x10U) >> 3) & 1U;
		entry->wifi_ssid = (in_port - 0x10U) & 7U;
		entry->max_l3_len = ETH_DATA_LEN - (tx_pppoe ? 8U : 0U);
		ether_addr_copy(entry->match_router_mac,
				has_eth_match ? match_dmac : router_mac);
		entry->l4_proto = basic.key->ip_proto;
		entry->sport_be = ports.key->src;
		entry->dport_be = ports.key->dst;
		if (!is_ipv6) {
			entry->sip4_be = v4.key->src;
			entry->dip4_be = v4.key->dst;
			ukey = zx_pp_up_wifi_hash4(entry->in_ifindex,
						    entry->l4_proto,
						    entry->sip4_be,
						    entry->dip4_be,
						    entry->sport_be,
						    entry->dport_be);
		} else {
			entry->sip6 = v6.key->src;
			entry->dip6 = v6.key->dst;
			ukey = zx_pp_up_wifi_hash6(entry->in_ifindex,
						    entry->l4_proto,
						    &entry->sip6,
						    &entry->dip6,
						    entry->sport_be,
						    entry->dport_be);
		}
		hlist_add_head_rcu(&entry->up_wifi_hnode,
				   &offload->up_wifi_ht[ukey & (HASH_SIZE(offload->up_wifi_ht) - 1)]);
		entry->in_up_wifi_ht = true;
		atomic_inc(&offload->up_wifi_flows);
	}

	hash_add(offload->flow_ht, &entry->hnode, entry->cookie);
	list_add_tail(&entry->list, &offload->flow_list);
	if (entry->dir == ZX_PP_DIR_DN)
		offload->dn_flows_active++;
	offload->flows_active++;
	offload->flows_added++;
	zx_pp_sync_cla_mode_locked(offload);

	mutex_unlock(&offload->lock);
	dev_put(indev);
	return 0;

err_free_hash:
	clear_bit(hash_addr, offload->hash_used);
err_rel_flow:
	zx_pp_flow_op_release(offload, dir, flow_id, rx_vlan || cur_vlan);
err_rel_nh:
	if (!is_bridge)
		zx_pp_nh_release(offload, dir, nh_idx);
err_rel_smac:
	if (!is_bridge) {
		zx_pp_egress_ctx_release(offload, smac_idx);
		zx_pp_rx_mac_release(offload, rx_mac_slot0);
		zx_pp_rx_mac_release(offload, rx_mac_slot1);
	}
out_unlock:
	offload->flows_failed++;
	mutex_unlock(&offload->lock);
	kfree(entry);
out_put_in:
	dev_put(indev);
	return ret;
}

static int zx_pp_flow_destroy(struct zx_pp_offload *offload,
			      struct zx_pp_block_ctx *ctx,
			      struct flow_cls_offload *cls_flow)
{
	struct zx_pp_flow_entry *entry;

	mutex_lock(&offload->lock);
	entry = zx_pp_flow_lookup(offload, cls_flow->cookie);
	if (!entry ||
	    (ctx->is_indr ? (entry->in_ifindex != ctx->ifindex) : entry->is_wifi_in)) {
		mutex_unlock(&offload->lock);
		return -ENOENT;
	}
	zx_pp_flow_remove_locked(offload, entry);
	mutex_unlock(&offload->lock);
	return 0;
}

static int zx_pp_flow_stats(struct zx_pp_offload *offload,
			    struct zx_pp_block_ctx *ctx,
			    struct flow_cls_offload *cls_flow)
{
	struct zx_pp_flow_entry *entry;
	u32 sta[2] = { 0, 0 };
	u32 age_val = 0;
	u64 delta_bytes = 0;
	u32 r;
	bool hit = false;
	int ret;

	mutex_lock(&offload->lock);
	entry = zx_pp_flow_lookup(offload, cls_flow->cookie);
	if (!entry ||
	    (ctx->is_indr ? (entry->in_ifindex != ctx->ifindex) : entry->is_wifi_in)) {
		mutex_unlock(&offload->lock);
		return -ENOENT;
	}

	/* PP_CLA_FLOW_STA_CFG=0x0f enables read-clear (rc_en=1); sta[0] is already a delta. */
	ret = zx_pp_cla_read(offload->eth, 28, entry->stat_idx, sta, 2);
	if (!ret) {
		entry->last_raw0 = sta[0];
		entry->last_raw1 = sta[1];
		delta_bytes = sta[0];
		entry->last_bytes = delta_bytes;
		entry->total_bytes += delta_bytes;
		offload->hw_bytes_total += delta_bytes;
	}

	for (r = 29U; r <= 30U; r++) {
		age_val = 0;
		if (!zx_pp_cla_read(offload->eth, r, entry->hash_addr,
				    &age_val, 1) && (age_val & 1U)) {
			u32 zero = 0;

			zx_pp_cla_write(offload->eth, r, entry->hash_addr,
					&zero, 1);
			hit = true;
		}
	}
	if (hit || delta_bytes > 0)
		entry->last_used = jiffies;

	flow_stats_update(&cls_flow->stats, delta_bytes, 0, 0,
			  entry->last_used, FLOW_ACTION_HW_STATS_IMMEDIATE);
	mutex_unlock(&offload->lock);
	return 0;
}

static int zx_pp_offload_block_cb(enum tc_setup_type type, void *type_data,
				  void *cb_priv)
{
	struct zx_pp_block_ctx *ctx = cb_priv;
	struct zx_pp_offload *offload = ctx ? ctx->eth->offload : NULL;
	struct flow_cls_offload *cls_flow = type_data;

	if (!offload || type != TC_SETUP_CLSFLOWER)
		return -EOPNOTSUPP;

	switch (cls_flow->command) {
	case FLOW_CLS_REPLACE:
		return zx_pp_flow_replace(offload, ctx, cls_flow);
	case FLOW_CLS_DESTROY:
		return zx_pp_flow_destroy(offload, ctx, cls_flow);
	case FLOW_CLS_STATS:
		return zx_pp_flow_stats(offload, ctx, cls_flow);
	default:
		return -EOPNOTSUPP;
	}
}

static void zx_pp_block_ctx_release(void *cb_priv)
{
	kfree(cb_priv);
}

static void zx_pp_flush_block_locked(struct zx_pp_offload *offload,
				     const void *block, bool is_indr,
				     int ifindex)
{
	struct zx_pp_flow_entry *entry, *tmp;

	list_for_each_entry_safe(entry, tmp, &offload->flow_list, list) {
		if (entry->block != block)
			continue;
		if (is_indr ? (entry->in_ifindex != ifindex) : entry->is_wifi_in)
			continue;
		zx_pp_flow_remove_locked(offload, entry);
	}
}

static int zx_pp_indr_setup_cb(struct net_device *dev, struct Qdisc *sch,
			       void *cb_priv, enum tc_setup_type type,
			       void *type_data, void *data,
			       void (*cleanup)(struct flow_block_cb *block_cb))
{
	struct zx_pp_offload *offload = cb_priv;
	struct zx_eth *eth = offload ? offload->eth : NULL;
	struct flow_block_offload *f = type_data;
	struct flow_block_cb *block_cb;
	struct zx_pp_block_ctx *ctx;
	const struct nf_flowtable *ft;
	int slot;

	if (!offload || !eth || !eth->idm_ready || type != TC_SETUP_FT ||
	    !zx_pp_is_wifi_netdev(dev))
		return -EOPNOTSUPP;

	switch (f->command) {
	case FLOW_BLOCK_BIND:
		mutex_lock(&offload->lock);
		block_cb = flow_block_cb_lookup(f->block, zx_pp_offload_block_cb,
						dev);
		if (!block_cb) {
			slot = zx_pp_wifi_alloc_slot_locked(offload, dev, true);
			if (slot < 0) {
				mutex_unlock(&offload->lock);
				return slot;
			}
			ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);
			if (!ctx) {
				mutex_unlock(&offload->lock);
				return -ENOMEM;
			}
			ft = container_of(f->block, struct nf_flowtable,
					  flow_block);
			ctx->eth = eth;
			ctx->block = f->block;
			ctx->is_bridge = ft->type &&
					 ft->type->family == NFPROTO_BRIDGE;
			ctx->is_indr = true;
			ctx->ifindex = dev->ifindex;
			block_cb = flow_indr_block_cb_alloc(zx_pp_offload_block_cb,
							    dev, ctx,
							    zx_pp_block_ctx_release,
							    f, dev, sch, data,
							    offload, cleanup);
			if (IS_ERR(block_cb)) {
				int err = PTR_ERR(block_cb);

				kfree(ctx);
				mutex_unlock(&offload->lock);
				return err;
			}
			flow_block_cb_add(block_cb, f);
			list_add_tail(&block_cb->driver_list,
				      &offload->block_cb_list);
		} else {
			flow_block_cb_incref(block_cb);
		}
		mutex_unlock(&offload->lock);
		return 0;

	case FLOW_BLOCK_UNBIND:
		mutex_lock(&offload->lock);
		block_cb = flow_block_cb_lookup(f->block, zx_pp_offload_block_cb,
						dev);
		if (!block_cb) {
			mutex_unlock(&offload->lock);
			return -ENOENT;
		}
		if (flow_block_cb_decref(block_cb) == 0) {
			zx_pp_flush_block_locked(offload, f->block, true,
						 dev->ifindex);
			list_del_init(&block_cb->driver_list);
			flow_indr_block_cb_remove(block_cb, f);
		}
		mutex_unlock(&offload->lock);
		return 0;

	default:
		return -EOPNOTSUPP;
	}
}

int zx279131_pp_setup_tc(struct net_device *ndev, enum tc_setup_type type,
			 void *type_data)
{
	struct zx_eth *eth = zx279131_eth_get_singleton();
	struct zx_pp_offload *offload = eth ? eth->offload : NULL;
	struct flow_block_offload *f = type_data;
	struct flow_block_cb *block_cb;
	struct zx_pp_block_ctx *ctx;
	const struct nf_flowtable *ft;
	u8 dummy_port;

	if (!offload || type != TC_SETUP_FT)
		return -EOPNOTSUPP;

	if (zx_pp_map_in_port(eth, ndev, &dummy_port))
		return -EOPNOTSUPP;

	switch (f->command) {
	case FLOW_BLOCK_BIND:
		mutex_lock(&offload->lock);
		block_cb = flow_block_cb_lookup(f->block, zx_pp_offload_block_cb,
						eth);
		if (!block_cb) {
			ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);
			if (!ctx) {
				mutex_unlock(&offload->lock);
				return -ENOMEM;
			}
			ft = container_of(f->block, struct nf_flowtable,
					  flow_block);
			ctx->eth = eth;
			ctx->block = f->block;
			ctx->is_bridge = ft->type &&
					 ft->type->family == NFPROTO_BRIDGE;
			block_cb = flow_block_cb_alloc(zx_pp_offload_block_cb,
						       eth, ctx,
						       zx_pp_block_ctx_release);
			if (IS_ERR(block_cb)) {
				int err = PTR_ERR(block_cb);

				kfree(ctx);
				mutex_unlock(&offload->lock);
				return err;
			}
			flow_block_cb_add(block_cb, f);
			list_add_tail(&block_cb->driver_list,
				      &offload->block_cb_list);
		} else {
			flow_block_cb_incref(block_cb);
		}
		mutex_unlock(&offload->lock);
		return 0;

	case FLOW_BLOCK_UNBIND:
		mutex_lock(&offload->lock);
		block_cb = flow_block_cb_lookup(f->block, zx_pp_offload_block_cb,
						eth);
		if (!block_cb) {
			mutex_unlock(&offload->lock);
			return -ENOENT;
		}
		if (flow_block_cb_decref(block_cb) == 0) {
			zx_pp_flush_block_locked(offload, f->block, false, 0);
			list_del(&block_cb->driver_list);
			flow_block_cb_remove(block_cb, f);
		}
		mutex_unlock(&offload->lock);
		return 0;

	default:
		return -EOPNOTSUPP;
	}
}

void zx279131_pp_offload_flush_dev(struct zx_eth *eth, struct net_device *ndev)
{
	struct zx_pp_offload *offload = eth ? eth->offload : NULL;
	struct zx_pp_flow_entry *entry, *tmp;
	int ifindex;

	if (!offload || !ndev)
		return;

	ifindex = ndev->ifindex;
	mutex_lock(&offload->lock);
	list_for_each_entry_safe(entry, tmp, &offload->flow_list, list) {
		if (entry->in_ifindex == ifindex || entry->out_ifindex == ifindex)
			zx_pp_flow_remove_locked(offload, entry);
	}
	mutex_unlock(&offload->lock);
}

static void zx_pp_flush_all_locked(struct zx_pp_offload *offload)
{
	struct zx_pp_flow_entry *entry, *tmp;

	list_for_each_entry_safe(entry, tmp, &offload->flow_list, list)
		zx_pp_flow_remove_locked(offload, entry);
}

void zx279131_pp_offload_flush_all(struct zx_eth *eth)
{
	struct zx_pp_offload *offload = eth ? eth->offload : NULL;

	if (!offload)
		return;

	mutex_lock(&offload->lock);
	zx_pp_flush_all_locked(offload);
	mutex_unlock(&offload->lock);
}

static bool zx_pp_is_tracked_netdev(struct zx_eth *eth,
				    const struct net_device *dev)
{
	u8 p;

	if (!dev)
		return false;
	if (!zx_pp_map_in_port(eth, dev, &p))
		return true;
	if (is_vlan_dev(dev))
		return !zx_pp_map_in_port(eth, vlan_dev_real_dev(dev), &p);
	return false;
}

static int zx_pp_netdev_event(struct notifier_block *nb, unsigned long event,
			      void *ptr)
{
	struct zx_pp_offload *offload =
		container_of(nb, struct zx_pp_offload, netdev_nb);
	struct net_device *ndev = netdev_notifier_info_to_dev(ptr);
	struct zx_eth *eth = offload->eth;

	switch (event) {
	case NETDEV_DOWN:
	case NETDEV_UNREGISTER:
	case NETDEV_CHANGEADDR:
	case NETDEV_CHANGEMTU:
	case NETDEV_CHANGEUPPER:
		if (zx_pp_is_wifi_netdev(ndev)) {
			zx279131_pp_offload_flush_dev(eth, ndev);
			if (event == NETDEV_UNREGISTER) {
				bool rel;

				mutex_lock(&offload->lock);
				rel = zx_pp_wifi_release_ifindex_locked(offload,
									ndev->ifindex);
				mutex_unlock(&offload->lock);
				if (rel)
					synchronize_net();
			}
		} else if (zx_pp_is_tracked_netdev(eth, ndev)) {
			zx279131_pp_offload_flush_all(eth);
		} else if (ndev->type == ARPHRD_PPP &&
			   (event == NETDEV_DOWN ||
			    event == NETDEV_UNREGISTER)) {
			struct zx_pp_flow_entry *entry, *tmp;

			mutex_lock(&offload->lock);
			list_for_each_entry_safe(entry, tmp,
						 &offload->flow_list, list) {
				if (entry->rx_pppoe || entry->tx_pppoe)
					zx_pp_flow_remove_locked(offload,
								 entry);
			}
			mutex_unlock(&offload->lock);
		}
		break;
	}
	return NOTIFY_DONE;
}

static unsigned int zx_pp_wifi_ingress(void *priv, struct sk_buff *skb,
				       const struct nf_hook_state *state)
{
	struct zx_pp_offload *offload = priv;
	struct zx_eth *eth = offload->eth;
	const struct ethhdr *eh;
	struct zx_pp_flow_entry *entry;
	u8 chan = 0, ssid = 0;
	bool matched = false;
	u32 ukey, l3_len;

	if (likely(!atomic_read(&offload->up_wifi_flows)))
		return NF_ACCEPT;

	if (!eth->idm_ready || !state->in ||
	    skb->pkt_type == PACKET_BROADCAST ||
	    skb->pkt_type == PACKET_MULTICAST ||
	    skb_vlan_tag_present(skb))
		return NF_ACCEPT;

	if (!zx_pp_is_wifi_netdev(state->in))
		return NF_ACCEPT;

	if (!skb_mac_header_was_set(skb) ||
	    skb->data - skb_mac_header(skb) != ETH_HLEN)
		return NF_ACCEPT;

	eh = eth_hdr(skb);
	if (unlikely(eh->h_proto != skb->protocol))
		return NF_ACCEPT;

	if (skb->protocol == htons(ETH_P_IP)) {
		const struct iphdr *iph;
		u32 ip_len, min_l4;
		__be16 sport, dport;

		if (unlikely(!pskb_may_pull(skb, sizeof(*iph))))
			return NF_ACCEPT;
		iph = ip_hdr(skb);
		if (unlikely(iph->ihl != 5 ||
			     (iph->frag_off & htons(IP_MF | IP_OFFSET)) ||
			     iph->ttl <= 1))
			return NF_ACCEPT;

		if (iph->protocol == IPPROTO_TCP)
			min_l4 = sizeof(struct tcphdr);
		else if (iph->protocol == IPPROTO_UDP)
			min_l4 = sizeof(struct udphdr);
		else
			return NF_ACCEPT;

		ip_len = ntohs(iph->tot_len);
		if (unlikely(ip_len < sizeof(*iph) + min_l4 || ip_len > skb->len))
			return NF_ACCEPT;
		if (unlikely(!pskb_may_pull(skb, sizeof(*iph) + min_l4)))
			return NF_ACCEPT;

		eh = eth_hdr(skb);
		iph = ip_hdr(skb);
		if (iph->protocol == IPPROTO_TCP) {
			const struct tcphdr *th = (const struct tcphdr *)(iph + 1);

			if (unlikely(th->syn || th->fin || th->rst))
				return NF_ACCEPT;
			sport = th->source;
			dport = th->dest;
			l3_len = skb_is_gso(skb) ?
				 ((u32)skb_shinfo(skb)->gso_size + sizeof(*iph) + ((u32)th->doff << 2)) :
				 ip_len;
		} else {
			const struct udphdr *uh = (const struct udphdr *)(iph + 1);

			sport = uh->source;
			dport = uh->dest;
			l3_len = skb_is_gso(skb) ?
				 ((u32)skb_shinfo(skb)->gso_size + sizeof(*iph) + sizeof(*uh)) :
				 ip_len;
		}

		ukey = zx_pp_up_wifi_hash4(state->in->ifindex, iph->protocol,
					   iph->saddr, iph->daddr, sport, dport);
		rcu_read_lock();
		hlist_for_each_entry_rcu(entry,
					 &offload->up_wifi_ht[ukey & (HASH_SIZE(offload->up_wifi_ht) - 1)],
					 up_wifi_hnode) {
			if (entry->in_ifindex == state->in->ifindex &&
			    !entry->is_ipv6 &&
			    entry->l4_proto == iph->protocol &&
			    entry->sip4_be == iph->saddr &&
			    entry->dip4_be == iph->daddr &&
			    entry->sport_be == sport &&
			    entry->dport_be == dport &&
			    ether_addr_equal(eh->h_dest, entry->match_router_mac) &&
			    likely(l3_len <= entry->max_l3_len)) {
				chan = entry->wifi_chan;
				ssid = entry->wifi_ssid;
				matched = true;
				break;
			}
		}
		rcu_read_unlock();
	} else if (skb->protocol == htons(ETH_P_IPV6)) {
		const struct ipv6hdr *ip6h;
		u32 min_l4, pay_len;
		__be16 sport, dport;

		if (unlikely(!pskb_may_pull(skb, sizeof(*ip6h))))
			return NF_ACCEPT;
		ip6h = ipv6_hdr(skb);
		if (unlikely(ip6h->hop_limit <= 1))
			return NF_ACCEPT;

		if (ip6h->nexthdr == IPPROTO_TCP)
			min_l4 = sizeof(struct tcphdr);
		else if (ip6h->nexthdr == IPPROTO_UDP)
			min_l4 = sizeof(struct udphdr);
		else
			return NF_ACCEPT;

		pay_len = ntohs(ip6h->payload_len);
		if (unlikely(pay_len < min_l4 ||
			     sizeof(*ip6h) + pay_len > skb->len))
			return NF_ACCEPT;
		if (unlikely(!pskb_may_pull(skb, sizeof(*ip6h) + min_l4)))
			return NF_ACCEPT;

		eh = eth_hdr(skb);
		ip6h = ipv6_hdr(skb);
		if (ip6h->nexthdr == IPPROTO_TCP) {
			const struct tcphdr *th = (const struct tcphdr *)(ip6h + 1);

			if (unlikely(th->syn || th->fin || th->rst))
				return NF_ACCEPT;
			sport = th->source;
			dport = th->dest;
			l3_len = skb_is_gso(skb) ?
				 ((u32)skb_shinfo(skb)->gso_size + sizeof(*ip6h) + ((u32)th->doff << 2)) :
				 (sizeof(*ip6h) + pay_len);
		} else {
			const struct udphdr *uh = (const struct udphdr *)(ip6h + 1);

			sport = uh->source;
			dport = uh->dest;
			l3_len = skb_is_gso(skb) ?
				 ((u32)skb_shinfo(skb)->gso_size + sizeof(*ip6h) + sizeof(*uh)) :
				 (sizeof(*ip6h) + pay_len);
		}

		ukey = zx_pp_up_wifi_hash6(state->in->ifindex, ip6h->nexthdr,
					   &ip6h->saddr, &ip6h->daddr,
					   sport, dport);
		rcu_read_lock();
		hlist_for_each_entry_rcu(entry,
					 &offload->up_wifi_ht[ukey & (HASH_SIZE(offload->up_wifi_ht) - 1)],
					 up_wifi_hnode) {
			if (entry->in_ifindex == state->in->ifindex &&
			    entry->is_ipv6 &&
			    entry->l4_proto == ip6h->nexthdr &&
			    ipv6_addr_equal(&entry->sip6, &ip6h->saddr) &&
			    ipv6_addr_equal(&entry->dip6, &ip6h->daddr) &&
			    entry->sport_be == sport &&
			    entry->dport_be == dport &&
			    ether_addr_equal(eh->h_dest, entry->match_router_mac) &&
			    likely(l3_len <= entry->max_l3_len)) {
				chan = entry->wifi_chan;
				ssid = entry->wifi_ssid;
				matched = true;
				break;
			}
		}
		rcu_read_unlock();
	}

	if (!matched)
		return NF_ACCEPT;

	if (unlikely(skb_shared(skb))) {
		struct sk_buff *nskb = skb_copy(skb, GFP_ATOMIC);

		if (!nskb)
			return NF_ACCEPT;
		consume_skb(skb);
		skb = nskb;
	} else if (unlikely(skb_cow_head(skb, ETH_HLEN))) {
		return NF_ACCEPT;
	}

	if (skb_is_gso(skb)) {
		struct sk_buff *segs, *seg, *next;

		skb->mac_len = ETH_HLEN;
		__skb_push(skb, ETH_HLEN);
		skb_reset_mac_header(skb);
		segs = skb_gso_segment(skb, 0);
		if (IS_ERR(segs)) {
			__skb_pull(skb, ETH_HLEN);
			return NF_ACCEPT;
		}
		if (segs) {
			consume_skb(skb);
			skb_list_walk_safe(segs, seg, next) {
				seg->next = NULL;
				if (unlikely(skb_is_nonlinear(seg) &&
					     skb_linearize(seg))) {
					kfree_skb(seg);
					continue;
				}
				zx279131_idm_xmit(eth, seg, chan, ssid);
			}
			return NF_STOLEN;
		}
		if (unlikely(skb->ip_summed == CHECKSUM_PARTIAL &&
			     skb_checksum_help(skb))) {
			__skb_pull(skb, ETH_HLEN);
			return NF_ACCEPT;
		}
		if (unlikely(skb_is_nonlinear(skb) && skb_linearize(skb))) {
			__skb_pull(skb, ETH_HLEN);
			return NF_ACCEPT;
		}
		zx279131_idm_xmit(eth, skb, chan, ssid);
		return NF_STOLEN;
	}

	if (unlikely(skb->ip_summed == CHECKSUM_PARTIAL &&
		     skb_checksum_help(skb)))
		return NF_ACCEPT;

	if (unlikely(skb_is_nonlinear(skb) && skb_linearize(skb)))
		return NF_ACCEPT;

	__skb_push(skb, ETH_HLEN);
	zx279131_idm_xmit(eth, skb, chan, ssid);
	return NF_STOLEN;
}

static u32 zx_pp_read_br_lan_ipv4(void)
{
	struct net_device *dev;
	struct in_device *in_dev;
	const struct in_ifaddr *ifa;
	u32 addr = 0xc0a80101U;

	rcu_read_lock();
	dev = dev_get_by_name_rcu(&init_net, "br-lan");
	if (dev) {
		in_dev = __in_dev_get_rcu(dev);
		if (in_dev) {
			in_dev_for_each_ifa_rcu(ifa, in_dev) {
				addr = ntohl(ifa->ifa_local);
				break;
			}
		}
	}
	rcu_read_unlock();
	return addr;
}

static int zx_pp_inetaddr_event(struct notifier_block *nb, unsigned long event,
				void *ptr)
{
	struct zx_pp_offload *offload =
		container_of(nb, struct zx_pp_offload, inetaddr_nb);
	struct in_ifaddr *ifa = ptr;
	struct net_device *ndev = ifa && ifa->ifa_dev ? ifa->ifa_dev->dev : NULL;
	u32 addr;

	if (!ndev || strcmp(ndev->name, "br-lan") != 0)
		return NOTIFY_DONE;

	switch (event) {
	case NETDEV_UP:
	case NETDEV_DOWN:
	case NETDEV_CHANGE:
		addr = zx_pp_read_br_lan_ipv4();
		mutex_lock(&offload->lock);
		offload->local_ipv4 = addr;
		if (offload->hw_cla_active)
			pp_w(offload->eth, PP_CLA_LOCAL_IPV4, addr);
		mutex_unlock(&offload->lock);
		break;
	}
	return NOTIFY_DONE;
}

static int zx_pp_offload_debugfs_show(struct seq_file *m, void *v)
{
	struct zx_pp_offload *offload = m->private;
	struct zx_eth *eth = offload->eth;
	struct zx_pp_flow_entry *entry;
	u32 dn_drop;
	int i;

	mutex_lock(&offload->lock);
	dn_drop = pp_r(eth, 0x0c298U);
	seq_printf(m, "enabled: %u hw_cla_active: %u dn_flows: %u local_ip: 0x%08x\n",
		   offload->enabled, offload->hw_cla_active,
		   offload->dn_flows_active, offload->local_ipv4);
	seq_printf(m, "pp_cla_cfg0: 0x%08x (orig 0x%08x) cfg2: 0x%08x\n",
		   pp_r(eth, PP_CLA_CFG0), offload->orig_cla_cfg0,
		   pp_r(eth, PP_CLA_CFG2));
	seq_printf(m, "pp_cla_cfg1: 0x%08x ttl_cfg: 0x%08x oth_idx: 0x%08x outspace: 0x%08x sta_cfg: 0x%08x\n",
		   pp_r(eth, PP_CLA_CFG1), pp_r(eth, PP_CLA_TTL_CFG),
		   pp_r(eth, PP_CLA_OTH_IDX), pp_r(eth, PP_CLA_OUTSPACE),
		   pp_r(eth, PP_CLA_FLOW_STA_CFG));
	seq_printf(m, "cla_up_cnt: fwd=%u trap=%u drop=%u cla_dn_cnt: fwd=%u trap=%u drop=%u\n",
		   pp_r(eth, PP_CLA_UP_FWD_CNT), pp_r(eth, PP_CLA_UP_TRAP_CNT),
		   pp_r(eth, PP_CLA_UP_DROP_CNT), pp_r(eth, PP_CLA_DN_FWD_CNT),
		   pp_r(eth, PP_CLA_DN_TRAP_CNT), pp_r(eth, PP_CLA_DN_DROP_CNT));
	seq_printf(m, "pp_fwd_cnt: red_fwd=%u red_drop=%u dn_red_drop=%u/%u dopc_in=%u qmg_dn_hw=%u usch_out=%u uopc_tx=%u dopc_rx=0x%08x dopc_modi=%u dopc_tx=0x%08x\n",
		   pp_r(eth, 0x0c210U), pp_r(eth, 0x0c218U),
		   dn_drop >> 16, dn_drop & 0xffffU,
		   pp_r(eth, 0x1405cU), pp_r(eth, 0x14068U),
		   pp_r(eth, 0x1c204U), pp_r(eth, 0x20070U),
		   pp_r(eth, 0x28088U), pp_r(eth, 0x280b4U),
		   pp_r(eth, 0x28080U));
	seq_printf(m, "sw_sqmg_cnt: succ=%u red_fail=%u bp_fail=%u desc_drop=%u aful=%u smac0_tx=%u smac0_rx=%u\n",
		   sw_r(eth, 0x201d8U), sw_r(eth, 0x201d4U),
		   sw_r(eth, 0x201e0U), sw_r(eth, 0x201e4U),
		   pp_r(eth, 0x2809cU),
		   sw_r(eth, SW_SMAC_PORT(0) + 0x718U),
		   sw_r(eth, SW_SMAC_PORT(0) + 0x780U));
	seq_printf(m, "pp_bmu_red: bmu_free0=0x%04x red_in=%u red_up=%u red_dn=%u idm_rx_rdy=%u\n",
		   pp_r(eth, PP_BMU_FREE_CNT0) & 0x3fffU,
		   pp_r(eth, 0x0c0d8U), pp_r(eth, 0x0c0d0U),
		   pp_r(eth, 0x0c0d4U), sw_r(eth, IDM_RX_READY) & 0xffffU);
	seq_printf(m, "flows_active: %u added: %llu deleted: %llu failed: %llu hw_bytes_total: %llu\n",
		   offload->flows_active, offload->flows_added,
		   offload->flows_deleted, offload->flows_failed,
		   offload->hw_bytes_total);
	seq_printf(m, "idm_ready: %u up_wifi_flows: %d idm_rx: pkts=%lld bytes=%lld drops=%lld unmapped=%lld idm_tx: pkts=%lld bytes=%lld drops=%lld\n",
		   eth->idm_ready ? 1U : 0U,
		   atomic_read(&offload->up_wifi_flows),
		   (long long)atomic64_read(&eth->idm_rx_pkts),
		   (long long)atomic64_read(&eth->idm_rx_bytes),
		   (long long)atomic64_read(&eth->idm_rx_drops),
		   (long long)atomic64_read(&eth->idm_rx_unmapped),
		   (long long)atomic64_read(&eth->idm_tx_pkts),
		   (long long)atomic64_read(&eth->idm_tx_bytes),
		   (long long)atomic64_read(&eth->idm_tx_drops));

	seq_puts(m, "wifi_slots:\n");
	for (i = 0; i < ZX_IDM_WIFI_SLOTS; i++) {
		const struct zx_pp_wifi_slot *ws = &offload->wifi_slots[i];

		if (!ws->used)
			continue;
		seq_printf(m, "  [%d] name=%s ifindex=%d port=0x%02x essid=0x%02x chan=%d ssid=%d indr_bound=%u hook=%u\n",
			   i, ws->name, ws->ifindex, 0x10U + i, 0x30U + i,
			   i >> 3, i & 7, ws->indr_bound ? 1U : 0U,
			   ws->hook_registered ? 1U : 0U);
	}

	seq_puts(m, "egress_ctx:\n");
	for (i = 0; i < ZX_PP_EGRESS_CTX_SLOTS; i++) {
		const struct zx_pp_smac_ctx *c = &offload->egress_ctx[i];

		if (!c->used)
			continue;
		seq_printf(m, "  [%d] mac=%pM ref=%u snat=%u:%08x pppoe=%u:0x%04x\n",
			   i, c->mac, c->refcnt, c->has_snat_ip, c->snat_sip,
			   c->has_pppoe, c->pppoe_sid);
	}

	seq_puts(m, "rx_onu_macs:\n");
	for (i = 0; i < ARRAY_SIZE(offload->rx_macs); i++) {
		if (!offload->rx_macs[i].used)
			continue;
		seq_printf(m, "  [%d] mac=%pM ref=%u\n",
			   ZX_PP_EGRESS_CTX_SLOTS + i,
			   offload->rx_macs[i].mac,
			   offload->rx_macs[i].refcnt);
	}

	seq_puts(m, "active_flows:\n");
	list_for_each_entry(entry, &offload->flow_list, list) {
		seq_printf(m,
			   "  hash=0x%03x %s %s %s rule=0x%02x in=%u out=%u tcont=%u gem=0x%04x flow=%u nh=%u smac=%u vlan=%u(%u->%u p%u) pppoe=%u/%u:0x%04x bytes=%llu raw=%u/%u age_ms=%u\n",
			   entry->hash_addr,
			   entry->dir ? "DN" : "UP",
			   entry->is_bridge ? "L2" : "L3",
			   entry->is_ipv6 ? "v6" : "v4",
			   entry->rule_idx,
			   entry->in_port,
			   entry->out_port,
			   entry->tcont_idx,
			   entry->gem_id,
			   entry->flow_id,
			   entry->nh_idx,
			   entry->smac_idx,
			   entry->vlan_idx,
			   entry->rx_vlan ? entry->rx_vid : 0,
			   entry->tx_vlan ? entry->tx_vid : 0,
			   entry->tx_pcp,
			   entry->rx_pppoe,
			   entry->tx_pppoe,
			   entry->pppoe_sid,
			   entry->total_bytes,
			   entry->last_raw0,
			   entry->last_raw1,
			   jiffies_to_msecs(jiffies - entry->last_used));
	}
	mutex_unlock(&offload->lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(zx_pp_offload_debugfs);

static ssize_t zx_pp_enable_read(struct file *file, char __user *ubuf,
				 size_t count, loff_t *ppos)
{
	struct zx_pp_offload *offload = file->private_data;
	char buf[4];
	int len;

	mutex_lock(&offload->lock);
	len = scnprintf(buf, sizeof(buf), "%u\n", offload->enabled ? 1U : 0U);
	mutex_unlock(&offload->lock);
	return simple_read_from_buffer(ubuf, count, ppos, buf, len);
}

static ssize_t zx_pp_enable_write(struct file *file, const char __user *ubuf,
				  size_t count, loff_t *ppos)
{
	struct zx_pp_offload *offload = file->private_data;
	bool en;
	int ret;

	ret = kstrtobool_from_user(ubuf, count, &en);
	if (ret)
		return ret;

	mutex_lock(&offload->lock);
	if (en != offload->enabled) {
		offload->enabled = en;
		if (!en)
			zx_pp_flush_all_locked(offload);
		zx_pp_sync_cla_mode_locked(offload);
	}
	mutex_unlock(&offload->lock);
	return count;
}

static const struct file_operations zx_pp_enable_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = zx_pp_enable_read,
	.write = zx_pp_enable_write,
	.llseek = default_llseek,
};

static ssize_t zx_pp_reg_read(struct file *file, char __user *ubuf,
			      size_t count, loff_t *ppos)
{
	struct zx_pp_offload *offload = file->private_data;
	char buf[32];
	u32 off, val;
	int len;

	mutex_lock(&offload->lock);
	off = offload->dbg_reg_off;
	val = pp_r(offload->eth, off);
	mutex_unlock(&offload->lock);

	len = scnprintf(buf, sizeof(buf), "0x%05x: 0x%08x\n", off, val);
	return simple_read_from_buffer(ubuf, count, ppos, buf, len);
}

static ssize_t zx_pp_reg_write(struct file *file, const char __user *ubuf,
			       size_t count, loff_t *ppos)
{
	struct zx_pp_offload *offload = file->private_data;
	char buf[48];
	u32 off, val;
	ssize_t n;
	int parsed;

	if (count >= sizeof(buf))
		return -EINVAL;
	n = simple_write_to_buffer(buf, sizeof(buf) - 1, ppos, ubuf, count);
	if (n < 0)
		return n;
	buf[n] = '\0';

	parsed = sscanf(buf, "%x %x", &off, &val);
	if (parsed < 1 || off > 0x2fffcU || (off & 3U))
		return -EINVAL;

	mutex_lock(&offload->lock);
	offload->dbg_reg_off = off;
	if (parsed >= 2)
		pp_w(offload->eth, off, val);
	mutex_unlock(&offload->lock);
	return count;
}

static const struct file_operations zx_pp_reg_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = zx_pp_reg_read,
	.write = zx_pp_reg_write,
	.llseek = default_llseek,
};

static ssize_t zx_sw_reg_read(struct file *file, char __user *ubuf,
			      size_t count, loff_t *ppos)
{
	struct zx_pp_offload *offload = file->private_data;
	char buf[32];
	u32 off, val;
	int len;

	mutex_lock(&offload->lock);
	off = offload->dbg_sw_reg_off;
	val = sw_r(offload->eth, off);
	mutex_unlock(&offload->lock);

	len = scnprintf(buf, sizeof(buf), "0x%06x: 0x%08x\n", off, val);
	return simple_read_from_buffer(ubuf, count, ppos, buf, len);
}

static ssize_t zx_sw_reg_write(struct file *file, const char __user *ubuf,
			       size_t count, loff_t *ppos)
{
	struct zx_pp_offload *offload = file->private_data;
	char buf[48];
	u32 off, val;
	ssize_t n;
	int parsed;

	if (count >= sizeof(buf))
		return -EINVAL;
	n = simple_write_to_buffer(buf, sizeof(buf) - 1, ppos, ubuf, count);
	if (n < 0)
		return n;
	buf[n] = '\0';

	parsed = sscanf(buf, "%x %x", &off, &val);
	if (parsed < 1 || off > 0x2ffffcU || (off & 3U))
		return -EINVAL;

	mutex_lock(&offload->lock);
	offload->dbg_sw_reg_off = off;
	if (parsed >= 2)
		sw_w(offload->eth, off, val);
	mutex_unlock(&offload->lock);
	return count;
}

static const struct file_operations zx_sw_reg_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.read = zx_sw_reg_read,
	.write = zx_sw_reg_write,
	.llseek = default_llseek,
};

int zx279131_pp_offload_init(struct zx_eth *eth)
{
	struct zx_pp_offload *offload;
	int i, ret;

	offload = kzalloc(sizeof(*offload), GFP_KERNEL);
	if (!offload)
		return -ENOMEM;

	offload->eth = eth;
	mutex_init(&offload->lock);
	hash_init(offload->flow_ht);
	hash_init(offload->up_wifi_ht);
	atomic_set(&offload->up_wifi_flows, 0);
	INIT_LIST_HEAD(&offload->flow_list);
	INIT_LIST_HEAD(&offload->block_cb_list);
	offload->enabled = true;
	offload->dbg_reg_off = PP_CLA_CFG0;
	offload->dbg_sw_reg_off = 0x20060U;
	offload->local_ipv4 = zx_pp_read_br_lan_ipv4();
	eth->offload = offload;

	offload->orig_cla_cfg0 = pp_r(eth, PP_CLA_CFG0);
	offload->orig_cla_cfg2 = pp_r(eth, PP_CLA_CFG2);
	offload->orig_ttl_cfg = pp_r(eth, PP_CLA_TTL_CFG);
	offload->orig_oth_idx = pp_r(eth, PP_CLA_OTH_IDX);
	offload->orig_outspace = pp_r(eth, PP_CLA_OUTSPACE);
	offload->orig_cla_en = offload->orig_oth_idx;

	/* Preserve ONU MAC slot 0 programmed by zx_pp_write_mac(). */
	for (i = 1; i < ZX_PP_ONU_MAC_SLOTS; i++)
		zx_pp_clear_onu_mac_hw(eth, i);
	for (i = 0; i < ZX_PP_ONU_MAC_SLOTS; i++) {
		pp_w(eth, PP_PPPOE_SID(i), 0);
		pp_w(eth, PP_SNAT_SIP(i), 0);
	}

	pp_w(eth, PP_CLA_MTU_UP, 0x7fff7fffU);
	pp_w(eth, PP_CLA_OMCI_Q, 0xe0000000U);
	pp_w(eth, PP_CLA_HASH_POLY, 0x0000e4e4U);
	pp_w(eth, PP_CLA_HASH_POLY1, 0U);
	pp_w(eth, PP_CLA_OUTSPACE, 3U);
	pp_w(eth, PP_CLA_CACHE_SEL, 0U);
	pp_w(eth, PP_CLA_FLOW_STA_CFG, 0x0000000fU);
	pp_w(eth, PP_CLA_LOCAL_IPV4, offload->local_ipv4);
	pp_w(eth, PP_CLA_OTH_IDX, 0x0000372dU);
	pp_w(eth, 0x04094U, 1U);
	pp_w(eth, PP_CLA_RCL_OTH_IDX, 0x0000372cU);

	ret = zx_pp_program_cla_tables(eth);
	if (ret)
		goto err_restore_cfg;

	zx_pp_sync_cla_mode_locked(offload);

	offload->netdev_nb.notifier_call = zx_pp_netdev_event;
	ret = register_netdevice_notifier(&offload->netdev_nb);
	if (ret)
		goto err_restore_cfg;
	offload->nb_registered = true;

	offload->inetaddr_nb.notifier_call = zx_pp_inetaddr_event;
	ret = register_inetaddr_notifier(&offload->inetaddr_nb);
	if (ret)
		goto err_unreg_netdev;
	offload->inet_nb_registered = true;

	if (eth->idm_ready) {
		ret = flow_indr_dev_register(zx_pp_indr_setup_cb, offload);
		if (ret)
			goto err_unreg_inet;
		offload->indr_registered = true;
	}

	offload->dbg_dir = debugfs_create_dir("zx279131-pp", NULL);
	if (!IS_ERR_OR_NULL(offload->dbg_dir)) {
		offload->dbg_file = debugfs_create_file("offload", 0444,
							offload->dbg_dir,
							offload,
							&zx_pp_offload_debugfs_fops);
		offload->dbg_enable = debugfs_create_file("enable", 0644,
							  offload->dbg_dir,
							  offload,
							  &zx_pp_enable_fops);
		offload->dbg_reg = debugfs_create_file("reg", 0600,
						       offload->dbg_dir,
						       offload,
						       &zx_pp_reg_fops);
		offload->dbg_sw_reg = debugfs_create_file("sw_reg", 0600,
							  offload->dbg_dir,
							  offload,
							  &zx_sw_reg_fops);
	}

	dev_info(eth->dev,
		 "PP hardware flow offload initialized (CLA_CFG0=0x%08x OTH_IDX=0x%08x OUTSPACE=0x%08x)\n",
		 pp_r(eth, PP_CLA_CFG0), pp_r(eth, PP_CLA_OTH_IDX),
		 pp_r(eth, PP_CLA_OUTSPACE));
	return 0;

err_unreg_inet:
	if (offload->inet_nb_registered) {
		unregister_inetaddr_notifier(&offload->inetaddr_nb);
		offload->inet_nb_registered = false;
	}
err_unreg_netdev:
	if (offload->nb_registered) {
		unregister_netdevice_notifier(&offload->netdev_nb);
		offload->nb_registered = false;
	}
err_restore_cfg:
	pp_w(eth, PP_CLA_CFG0, offload->orig_cla_cfg0);
	pp_w(eth, PP_CLA_CFG2, offload->orig_cla_cfg2);
	pp_w(eth, PP_CLA_TTL_CFG, offload->orig_ttl_cfg);
	pp_w(eth, PP_CLA_OTH_IDX, offload->orig_oth_idx);
	pp_w(eth, PP_CLA_OUTSPACE, offload->orig_outspace);
	eth->offload = NULL;
	kfree(offload);
	return ret;
}

void zx279131_pp_offload_exit(struct zx_eth *eth)
{
	struct zx_pp_offload *offload = eth ? eth->offload : NULL;
	int i;

	if (!offload)
		return;

	mutex_lock(&offload->lock);
	for (i = 0; i < ZX_IDM_WIFI_SLOTS; i++) {
		struct zx_pp_wifi_slot *ws = &offload->wifi_slots[i];

		if (ws->hook_registered) {
			nf_unregister_net_hook(&init_net, &ws->ingress_hook);
			ws->hook_registered = false;
		}
		ws->dev = NULL;
	}
	mutex_unlock(&offload->lock);
	synchronize_net();

	if (offload->inet_nb_registered) {
		unregister_inetaddr_notifier(&offload->inetaddr_nb);
		offload->inet_nb_registered = false;
	}

	if (offload->nb_registered) {
		unregister_netdevice_notifier(&offload->netdev_nb);
		offload->nb_registered = false;
	}

	debugfs_remove_recursive(offload->dbg_dir);
	zx279131_pp_offload_flush_all(eth);
	for (i = 0; i < ZX_IDM_WIFI_SLOTS; i++)
		zx279131_idm_set_wifi_dev(eth, i, NULL);
	synchronize_rcu();
	if (offload->indr_registered) {
		flow_indr_dev_unregister(zx_pp_indr_setup_cb, offload,
					 zx_pp_block_ctx_release);
		offload->indr_registered = false;
	}
	zx_pp_set_extra_index_active(eth, false);
	pp_w(eth, PP_CLA_CFG0, offload->orig_cla_cfg0);
	pp_w(eth, PP_CLA_CFG2, offload->orig_cla_cfg2);
	pp_w(eth, PP_CLA_TTL_CFG, offload->orig_ttl_cfg);
	pp_w(eth, PP_CLA_OTH_IDX, offload->orig_oth_idx);
	pp_w(eth, PP_CLA_OUTSPACE, offload->orig_outspace);
	eth->offload = NULL;
	kfree(offload);
}
