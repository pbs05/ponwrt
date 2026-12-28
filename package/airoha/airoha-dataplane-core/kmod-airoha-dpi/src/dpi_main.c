// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/jhash.h>
#include <linux/jiffies.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/random.h>
#include <linux/workqueue.h>
#include <linux/percpu.h>
#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
/* Local adaptation: upstream includes <linux/airoha_soc_bus.h> here, but
 * this module uses none of its symbols and ponwrt's kernel tree does not
 * carry the airoha soc-bus export patch, so the include is dropped.
 */
#include <linux/ip.h>
#include <linux/ipv6.h>
#include <linux/tcp.h>
#include <linux/udp.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <net/ip.h>
#include <net/ipv6.h>
#include <net/dst.h>
#include <net/neighbour.h>
#include <net/net_namespace.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_conntrack_core.h>
#include <net/netfilter/nf_conntrack_zones.h>
#include <net/netfilter/nf_conntrack_acct.h>
#include <net/netfilter/nf_flow_table.h>
#include "airoha-dpi.h"
#include "airoha_npu_mbox.h"

struct dpi_config dpi_cfg = {
	.enabled = true,
	.anti_bt = true,
	.audit_enabled = true,
	.audit_quic = true,
	.audit_dns = false,
	.bt_cos = 0,
	.elephant_cos = 1,
	.pps_guard_cos = 2,
	.default_cos = 2,
	.dpi_max_pkts = 16,
	.elephant_max_pkts = 1800,
	.elephant_bytes = 2U * 1024U * 1024U,
	.pps_guard_pps = 450,
};

struct dpi_stats dpi_st;
struct dpi_ruleset __rcu *dpi_active_rs;
DEFINE_MUTEX(dpi_rules_lock);

#define DPI_MAX_WAN_DEVS	8U

struct dpi_wan_dev_list {
	struct rcu_head rcu;
	u32 count;
	char names[DPI_MAX_WAN_DEVS][IFNAMSIZ];
};

static DEFINE_MUTEX(dpi_wan_devs_lock);
static struct dpi_wan_dev_list __rcu *dpi_wan_devs;

int dpi_set_wan_devs(const char *spec);
void dpi_format_wan_devs(char *buf, size_t buf_sz);

DEFINE_SPINLOCK(dpi_apps_lock);
struct dpi_app_stat *dpi_apps;
static struct hlist_head *dpi_app_ht;
u32 dpi_app_count;

DEFINE_SPINLOCK(dpi_flow_lock);
struct hlist_head dpi_flow_ht[DPI_FLOW_HASH_BUCKETS];
u32 dpi_flow_count;
u8 dpi_block_epoch = 1;
struct dpi_blocked_mac_entry dpi_blocked_macs[DPI_MAX_BLOCKED_MACS];
u32 dpi_blocked_mac_count;

struct dpi_group_entry dpi_groups[DPI_AUDIT_GRP_MAX + 1];
atomic_t dpi_rate_grp_mask = ATOMIC_INIT(0);

DEFINE_SPINLOCK(dpi_host_lim_lock);
struct dpi_host_limit_entry dpi_host_limits[DPI_MAX_HOST_LIMITS];
atomic_t dpi_host_lim_count = ATOMIC_INIT(0);

DEFINE_SPINLOCK(dpi_hw_hosts_lock);
struct dpi_hw_host_entry dpi_hw_hosts[DPI_HW_HOST_SLOTS];

atomic64_t dpi_ext_acnt_pkts = ATOMIC64_INIT(0);
atomic64_t dpi_ext_acnt_bytes = ATOMIC64_INIT(0);
atomic64_t dpi_cdm4_bypass_flows = ATOMIC64_INIT(0);

static u32 dpi_acnt_g0_slots;
static u32 dpi_acnt_g1_slots;
static u32 dpi_acnt_g2_slots;
static bool dpi_acnt_registered;

static u32 dpi_hash_seed;
static u32 dpi_evict_cursor;

/* Per-(LAN_IP, local_UDP_port) multi-peer bulk P2P swarm tracker (under dpi_flow_lock) */
#define DPI_P2P_SWARM_SLOTS		64U
#define DPI_P2P_SWARM_PEERS		16U
#define DPI_P2P_SWARM_BULK_PEERS	8U
#define DPI_P2P_SWARM_WINDOW_SEC	60U
#define DPI_P2P_SWARM_HOLD_SEC		90U
#define DPI_P2P_SWARM_MIN_PEERS		8U
#define DPI_P2P_SWARM_MIN_BULK		3U

struct dpi_p2p_ep_key {
	u8 family;
	__be16 local_port;
	union {
		__be32 v4;
		struct in6_addr v6;
	} lan_ip;
};

struct dpi_p2p_swarm_slot {
	bool used;
	struct dpi_p2p_ep_key ep;
	u32 peer_hashes[DPI_P2P_SWARM_PEERS];
	u32 bulk_hashes[DPI_P2P_SWARM_BULK_PEERS];
	u8 peer_count;
	u8 bulk_count;
	unsigned long window_start;
	unsigned long last_jiffies;
	unsigned long confirmed_until;
};

static struct dpi_p2p_swarm_slot dpi_p2p_swarm_tab[DPI_P2P_SWARM_SLOTS];

DEFINE_SPINLOCK(dpi_audit_lock);
struct dpi_audit_event *dpi_audit_ring;
u64 dpi_audit_next_seq;
u32 dpi_audit_count;

struct dpi_dns_dedup {
	u32 hash;
	unsigned long last_jiffies;
};
static struct dpi_dns_dedup dpi_dns_cache[DPI_DNS_DEDUP_SLOTS];

static DEFINE_PER_CPU(u8[DPI_PAYLOAD_CAP], dpi_scratch_buf);
static DEFINE_PER_CPU(u8[DPI_PAYLOAD_CAP], dpi_quic_buf);
static struct delayed_work dpi_gc_work;

#define DPI_GC_INTERVAL_SEC	15
#define DPI_FLOW_IDLE_SEC	180
#define DPI_BLOCKED_MAX_IDLE_SEC 86400

static u32 dpi_active_gen;

const char *dpi_source_name(u8 src)
{
	switch (src) {
	case DPI_SRC_TLS_SNI:	return "tls_sni";
	case DPI_SRC_QUIC_SNI:	return "quic_sni";
	case DPI_SRC_HTTP_HOST:	return "http_host";
	case DPI_SRC_OAF_BYTES:	return "oaf_bytes";
	case DPI_SRC_BT_DPI:	return "bt_dpi";
	case DPI_SRC_PORT_SIG:	return "port_sig";
	case DPI_SRC_ELEPHANT:	return "elephant";
	case DPI_SRC_PPS_GUARD:	return "pps_guard";
	case DPI_SRC_MANUAL:	return "manual";
	case DPI_SRC_EXEMPT:	return "exempt";
	case DPI_SRC_NFT_RULE:	return "nft_rule";
	case DPI_SRC_AUDIT_SNI:	return "audit_sni";
	case DPI_SRC_AUDIT_DNS:	return "audit_dns";
	default:		return "none";
	}
}

u16 dpi_stage_app(struct dpi_ruleset *rs, const char *app_id,
		  const char *app_name, u8 cos, u8 src, u8 audit_grp)
{
	char key_id[DPI_APP_ID_LEN];
	size_t klen;
	u32 h, bkt;
	struct dpi_app_stat *a;
	u16 slot = 0;

	if (!rs || !app_id || !*app_id)
		return 0;

	strscpy(key_id, app_id, sizeof(key_id));
	klen = strlen(key_id);
	if (!klen)
		return 0;
	h = jhash(key_id, (u32)klen, 0x41495241U);
	bkt = h & (DPI_APP_HASH_BUCKETS - 1U);

	spin_lock_bh(&dpi_apps_lock);
	if (!dpi_apps || !dpi_app_ht) {
		spin_unlock_bh(&dpi_apps_lock);
		return 0;
	}
	hlist_for_each_entry(a, &dpi_app_ht[bkt], id_hnode) {
		if (a->id_hash == h && strcmp(a->app_id, key_id) == 0) {
			/* Do not mutate active app metadata during staging; committed in dpi_commit_app_metadata() */
			slot = a->slot;
			goto record_meta;
		}
	}
	if (dpi_app_count + 1 < DPI_MAX_APPS) {
		slot = (u16)(++dpi_app_count);
		a = &dpi_apps[slot];
		memset(a, 0, sizeof(*a));
		a->slot = slot;
		a->id_hash = h;
		a->cos = cos;
		a->source = src;
		a->audit_grp = (audit_grp <= DPI_AUDIT_GRP_MAX) ? audit_grp : 0;
		a->blocked = (cos == DPI_COS_BLOCK) ? 1 : 0;
		strscpy(a->app_id, key_id, DPI_APP_ID_LEN);
		strscpy(a->app_name, (app_name && *app_name) ? app_name : key_id,
			DPI_APP_NAME_LEN);
		atomic64_set(&a->hits, 0);
		atomic64_set(&a->bytes, 0);
		atomic64_set(&a->blocked_pkts, 0);
		atomic64_set(&a->blocked_bytes, 0);
		hlist_add_head(&a->id_hnode, &dpi_app_ht[bkt]);
	}
record_meta:
	spin_unlock_bh(&dpi_apps_lock);

	if (slot > 0 && slot < DPI_MAX_APPS && rs->staged_apps) {
		struct dpi_staged_app_meta *m = &rs->staged_apps[slot];

		m->seen = 1;
		m->source = src;
		strscpy(m->app_name, (app_name && *app_name) ? app_name : key_id,
			DPI_APP_NAME_LEN);
	}
	return slot;
}

void dpi_rollback_staged_apps(u32 mark)
{
	u32 i;

	spin_lock_bh(&dpi_apps_lock);
	if (dpi_apps && mark < dpi_app_count) {
		for (i = mark + 1; i <= dpi_app_count && i < DPI_MAX_APPS; i++) {
			if (!hlist_unhashed(&dpi_apps[i].id_hnode))
				hlist_del_init(&dpi_apps[i].id_hnode);
			memset(&dpi_apps[i], 0, sizeof(dpi_apps[i]));
		}
		dpi_app_count = mark;
	}
	spin_unlock_bh(&dpi_apps_lock);
}

void dpi_commit_app_metadata(struct dpi_ruleset *rs)
{
	u32 i;

	if (!rs)
		return;

	spin_lock_bh(&dpi_apps_lock);
	if (!dpi_apps) {
		spin_unlock_bh(&dpi_apps_lock);
		kvfree(rs->staged_apps);
		rs->staged_apps = NULL;
		return;
	}
	for (i = 1; i <= dpi_app_count && i < DPI_MAX_APPS; i++) {
		dpi_apps[i].blocked = 0;
		dpi_apps[i].audit_grp = 0;
		dpi_apps[i].cos = DPI_COS_AUDIT;
		if (rs->staged_apps && rs->staged_apps[i].seen) {
			strscpy(dpi_apps[i].app_name, rs->staged_apps[i].app_name,
				DPI_APP_NAME_LEN);
			dpi_apps[i].source = rs->staged_apps[i].source;
		}
	}
	for (i = 0; i < rs->n_doms; i++) {
		const struct dpi_dom_rule *r = &rs->doms[i];

		if (r->app_slot > 0 && r->app_slot < DPI_MAX_APPS) {
			if (!dpi_apps[r->app_slot].blocked)
				dpi_apps[r->app_slot].cos = r->cos;
			if (dpi_dom_rule_is_blocked(rs, r)) {
				dpi_apps[r->app_slot].blocked = 1;
				dpi_apps[r->app_slot].cos = DPI_COS_BLOCK;
			}
			if (r->audit_grp > 0 && r->audit_grp <= DPI_AUDIT_GRP_MAX)
				dpi_apps[r->app_slot].audit_grp = r->audit_grp;
		}
	}
	for (i = 0; i < rs->n_sigs; i++) {
		const struct dpi_sig_rule *sr = &rs->sigs[i];

		if (sr->app_slot > 0 && sr->app_slot < DPI_MAX_APPS) {
			if (!dpi_apps[sr->app_slot].blocked)
				dpi_apps[sr->app_slot].cos = sr->cos;
			if (sr->blocked || (sr->audit_grp > 0 && sr->audit_grp <= DPI_AUDIT_GRP_MAX &&
					    (rs->block_grp_mask & BIT(sr->audit_grp)))) {
				dpi_apps[sr->app_slot].blocked = 1;
				dpi_apps[sr->app_slot].cos = DPI_COS_BLOCK;
			}
			if (sr->audit_grp > 0 && sr->audit_grp <= DPI_AUDIT_GRP_MAX)
				dpi_apps[sr->app_slot].audit_grp = sr->audit_grp;
		}
	}
	if (rs->proto_udp_app_slot > 0 && rs->proto_udp_app_slot < DPI_MAX_APPS) {
		u16 slot = rs->proto_udp_app_slot;
		bool blk = rs->proto_udp_blocked ||
			   (rs->proto_udp_grp > 0 && rs->proto_udp_grp <= DPI_AUDIT_GRP_MAX &&
			    !!(rs->block_grp_mask & BIT(rs->proto_udp_grp)));

		if (blk) {
			dpi_apps[slot].blocked = 1;
			dpi_apps[slot].cos = DPI_COS_BLOCK;
		}
		if (rs->proto_udp_grp > 0 && rs->proto_udp_grp <= DPI_AUDIT_GRP_MAX)
			dpi_apps[slot].audit_grp = rs->proto_udp_grp;
	}
	if (rs->proto_tcp_app_slot > 0 && rs->proto_tcp_app_slot < DPI_MAX_APPS) {
		u16 slot = rs->proto_tcp_app_slot;
		bool blk = rs->proto_tcp_blocked ||
			   (rs->proto_tcp_grp > 0 && rs->proto_tcp_grp <= DPI_AUDIT_GRP_MAX &&
			    !!(rs->block_grp_mask & BIT(rs->proto_tcp_grp)));

		if (blk) {
			dpi_apps[slot].blocked = 1;
			dpi_apps[slot].cos = DPI_COS_BLOCK;
		}
		if (rs->proto_tcp_grp > 0 && rs->proto_tcp_grp <= DPI_AUDIT_GRP_MAX)
			dpi_apps[slot].audit_grp = rs->proto_tcp_grp;
	}
	spin_unlock_bh(&dpi_apps_lock);

	kvfree(rs->staged_apps);
	rs->staged_apps = NULL;
}

void dpi_record_app_hit(u16 app_slot, u64 bytes)
{
	if (dpi_apps && app_slot > 0 && app_slot < DPI_MAX_APPS) {
		atomic64_inc(&dpi_apps[app_slot].hits);
		atomic64_add(bytes, &dpi_apps[app_slot].bytes);
	}
}

void dpi_record_block(u16 app_slot, u8 audit_grp, u64 bytes, bool new_flow)
{
	if (new_flow)
		atomic64_inc(&dpi_st.blocked_flows);
	atomic64_inc(&dpi_st.blocked_pkts);
	atomic64_add(bytes, &dpi_st.blocked_bytes);
	if (dpi_apps && app_slot > 0 && app_slot < DPI_MAX_APPS) {
		atomic64_inc(&dpi_apps[app_slot].blocked_pkts);
		atomic64_add(bytes, &dpi_apps[app_slot].blocked_bytes);
	}
	if (audit_grp > 0 && audit_grp <= DPI_AUDIT_GRP_MAX) {
		atomic64_inc(&dpi_st.blocked_grp_pkts[audit_grp]);
		atomic64_add(bytes, &dpi_st.blocked_grp_bytes[audit_grp]);
	}
}

void dpi_reset_block_stats(void)
{
	u32 i;

	atomic64_set(&dpi_st.blocked_flows, 0);
	atomic64_set(&dpi_st.blocked_pkts, 0);
	atomic64_set(&dpi_st.blocked_bytes, 0);
	for (i = 0; i <= DPI_AUDIT_GRP_MAX; i++) {
		atomic64_set(&dpi_st.blocked_grp_pkts[i], 0);
		atomic64_set(&dpi_st.blocked_grp_bytes[i], 0);
	}
	spin_lock_bh(&dpi_apps_lock);
	if (dpi_apps) {
		for (i = 1; i <= dpi_app_count && i < DPI_MAX_APPS; i++) {
			atomic64_set(&dpi_apps[i].blocked_pkts, 0);
			atomic64_set(&dpi_apps[i].blocked_bytes, 0);
		}
	}
	spin_unlock_bh(&dpi_apps_lock);
	spin_lock_bh(&dpi_flow_lock);
	for (i = 0; i < dpi_blocked_mac_count && i < DPI_MAX_BLOCKED_MACS; i++) {
		dpi_blocked_macs[i].blocked_pkts = 0;
		dpi_blocked_macs[i].blocked_bytes = 0;
	}
	spin_unlock_bh(&dpi_flow_lock);
}

void dpi_clear_audit_ring(void)
{
	spin_lock_bh(&dpi_audit_lock);
	dpi_audit_count = 0;
	memset(dpi_dns_cache, 0, sizeof(dpi_dns_cache));
	spin_unlock_bh(&dpi_audit_lock);
}

void dpi_audit_emit(const struct dpi_tuple_key *key, const u8 *lan_mac,
		    bool has_mac, u8 cos, u8 source, u8 audit_grp,
		    u16 app_slot, const char *host, u64 bytes)
{
	struct dpi_audit_event *ev;
	char local_aid[DPI_APP_ID_LEN] = "";
	char local_aname[DPI_APP_NAME_LEN] = "";
	u8 local_app_grp = 0;
	u8 ev_grp, l7_proto;
	u32 b32;
	u64 seq;

	if (!READ_ONCE(dpi_cfg.audit_enabled) || !dpi_audit_ring || !key)
		return;

	if (dpi_apps && app_slot > 0 && app_slot < DPI_MAX_APPS) {
		spin_lock_bh(&dpi_apps_lock);
		if (app_slot <= dpi_app_count) {
			strscpy(local_aid, dpi_apps[app_slot].app_id, sizeof(local_aid));
			strscpy(local_aname, dpi_apps[app_slot].app_name, sizeof(local_aname));
			local_app_grp = dpi_apps[app_slot].audit_grp;
		}
		spin_unlock_bh(&dpi_apps_lock);
	}

	ev_grp = audit_grp ? audit_grp : local_app_grp;

	spin_lock_bh(&dpi_audit_lock);
	seq = ++dpi_audit_next_seq;
	ev = &dpi_audit_ring[(seq - 1) & DPI_AUDIT_RING_MASK];
	memset(ev, 0, sizeof(*ev));
	ev->seq = seq;
	ev->ts_sec = ktime_get_real_seconds();
	ev->family = key->family;
	ev->proto = key->proto;
	ev->cos = cos;
	ev->source = source;
	ev->audit_grp = ev_grp;
	ev->has_mac = has_mac ? 1 : 0;
	if (has_mac && lan_mac)
		ether_addr_copy(ev->lan_mac, lan_mac);
	ev->sport = key->sport;
	ev->dport = key->dport;
	memcpy(&ev->ip, &key->ip, sizeof(ev->ip));
	ev->bytes = bytes;
	if (local_aid[0])
		strscpy(ev->app_id, local_aid, sizeof(ev->app_id));
	if (local_aname[0])
		strscpy(ev->app_name, local_aname, sizeof(ev->app_name));
	if (host && *host)
		strscpy(ev->host, host, sizeof(ev->host));
	if (dpi_audit_count < DPI_AUDIT_RING_SIZE)
		dpi_audit_count++;
	spin_unlock_bh(&dpi_audit_lock);

	atomic64_inc(&dpi_st.audit_events);

	switch (source) {
	case DPI_SRC_TLS_SNI:
	case DPI_SRC_QUIC_SNI:
	case DPI_SRC_AUDIT_SNI:
		l7_proto = AIROHA_NPU_DPI_L7_TLS_SNI;
		break;
	case DPI_SRC_HTTP_HOST:
		l7_proto = AIROHA_NPU_DPI_L7_HTTP_HOST;
		break;
	case DPI_SRC_BT_DPI:
		l7_proto = AIROHA_NPU_DPI_L7_BT_PEER;
		break;
	default:
		l7_proto = AIROHA_NPU_DPI_L7_UNKNOWN;
		break;
	}
	b32 = bytes > U32_MAX ? U32_MAX : (u32)bytes;
	dpi_npu_enqueue_audit(has_mac && lan_mac ? lan_mac : NULL,
			      ev_grp, l7_proto, b32, 0);
}

void dpi_reset_stats_all(void)
{
	u32 i;

	atomic64_set(&dpi_st.pkts_inspected, 0);
	atomic64_set(&dpi_st.flows_classified, 0);
	atomic64_set(&dpi_st.sni_hits, 0);
	atomic64_set(&dpi_st.quic_hits, 0);
	atomic64_set(&dpi_st.http_hits, 0);
	atomic64_set(&dpi_st.oaf_hits, 0);
	atomic64_set(&dpi_st.bt_hits, 0);
	atomic64_set(&dpi_st.webrtc_p2p_hits, 0);
	atomic64_set(&dpi_st.p2p_swarm_hits, 0);
	atomic64_set(&dpi_st.port_hits, 0);
	atomic64_set(&dpi_st.elephant_hits, 0);
	atomic64_set(&dpi_st.pps_guard_hits, 0);
	atomic64_set(&dpi_st.manual_overrides, 0);
	atomic64_set(&dpi_st.audit_events, 0);

	spin_lock_bh(&dpi_apps_lock);
	if (dpi_apps) {
		for (i = 1; i <= dpi_app_count && i < DPI_MAX_APPS; i++) {
			atomic64_set(&dpi_apps[i].hits, 0);
			atomic64_set(&dpi_apps[i].bytes, 0);
		}
	}
	spin_unlock_bh(&dpi_apps_lock);
	dpi_reset_block_stats();
	if (dpi_hw_acnt_g0_active()) {
		for (i = 0; i < DPI_AUDIT_GRP_MAX * 2U; i++)
			dpi_hw_acnt_clear_all(0, (u16)i);
	}
}

static bool dpi_tuple_from_key(const struct dpi_tuple_key *key,
			       struct nf_conntrack_tuple *tuple);
static void dpi_update_ct_mark_by_key(const struct dpi_tuple_key *key,
				      u32 set_bits, u32 clear_bits);

static void dpi_flow_remove_locked(struct dpi_flow_entry *fe)
{
	hlist_del(&fe->hnode);
	kfree(fe);
	if (dpi_flow_count > 0)
		dpi_flow_count--;
}

void dpi_clear_all_flows(void)
{
	u32 bkt;

	spin_lock_bh(&dpi_flow_lock);
	for (bkt = 0; bkt < DPI_FLOW_HASH_BUCKETS; bkt++) {
		struct dpi_flow_entry *fe;
		struct hlist_node *tmp;

		hlist_for_each_entry_safe(fe, tmp, &dpi_flow_ht[bkt], hnode) {
			/*
			 * Clear DPI_MARK_DONE on non-blocked entries so a later
			 * block-rule commit + offload flush re-inspects resumed flows.
			 * Blocked flows retain their DPI_MARK_BLOCKED_VAL epoch in ct->mark.
			 */
			if (!(fe->flags & DPI_FFLAG_ANY_BLOCKED))
				dpi_update_ct_mark_by_key(&fe->key, 0, DPI_MARK_DONE);
			dpi_flow_remove_locked(fe);
		}
	}
	dpi_flow_count = 0;
	memset(dpi_p2p_swarm_tab, 0, sizeof(dpi_p2p_swarm_tab));
	spin_unlock_bh(&dpi_flow_lock);
}

static bool dpi_tuple_from_key(const struct dpi_tuple_key *key,
			       struct nf_conntrack_tuple *tuple)
{
	memset(tuple, 0, sizeof(*tuple));
	tuple->dst.protonum = key->proto;
	tuple->dst.dir = IP_CT_DIR_ORIGINAL;
	tuple->src.u.all = key->sport;
	tuple->dst.u.all = key->dport;
	if (key->family == AF_INET) {
		tuple->src.l3num = NFPROTO_IPV4;
		tuple->src.u3.ip = key->ip.v4.src;
		tuple->dst.u3.ip = key->ip.v4.dst;
		return true;
	}
	if (key->family == AF_INET6) {
		tuple->src.l3num = NFPROTO_IPV6;
		tuple->src.u3.in6 = key->ip.v6.src;
		tuple->dst.u3.in6 = key->ip.v6.dst;
		return true;
	}
	return false;
}

static bool dpi_ct_exists_by_key(const struct dpi_tuple_key *key)
{
	struct nf_conntrack_tuple tuple;
	struct nf_conntrack_tuple_hash *h;

	if (!dpi_tuple_from_key(key, &tuple))
		return false;
	h = nf_conntrack_find_get(&init_net, &nf_ct_zone_dflt, &tuple);
	if (!h)
		return false;
	nf_ct_put(nf_ct_tuplehash_to_ctrack(h));
	return true;
}

static bool dpi_ct_is_offloaded_by_key(const struct dpi_tuple_key *key)
{
	struct nf_conntrack_tuple tuple;
	struct nf_conntrack_tuple_hash *h;
	struct nf_conn *ct;
	bool offloaded;

	if (!dpi_tuple_from_key(key, &tuple))
		return false;
	h = nf_conntrack_find_get(&init_net, &nf_ct_zone_dflt, &tuple);
	if (!h)
		return false;
	ct = nf_ct_tuplehash_to_ctrack(h);
	offloaded = test_bit(IPS_OFFLOAD_BIT, &ct->status);
	nf_ct_put(ct);
	return offloaded;
}

static void dpi_update_ct_mark_by_key(const struct dpi_tuple_key *key,
				      u32 set_bits, u32 clear_bits)
{
	struct nf_conntrack_tuple tuple;
	struct nf_conntrack_tuple_hash *h;
	struct nf_conn *ct;

	if (!dpi_tuple_from_key(key, &tuple))
		return;
	h = nf_conntrack_find_get(&init_net, &nf_ct_zone_dflt, &tuple);
	if (!h)
		return;
	ct = nf_ct_tuplehash_to_ctrack(h);
	if (ct)
		dpi_ct_mark_update(ct, set_bits, clear_bits);
	nf_ct_put(ct);
}

static bool dpi_ruleset_removed_blocks(const struct dpi_ruleset *old_rs,
				       const struct dpi_ruleset *new_rs)
{
	u32 i, j;

	if (!dpi_ruleset_has_blocks(old_rs))
		return false;
	if (!new_rs)
		return true;
	if (old_rs->block_grp_mask & ~new_rs->block_grp_mask)
		return true;
	if ((old_rs->proto_udp_blocked && !new_rs->proto_udp_blocked) ||
	    (old_rs->proto_tcp_blocked && !new_rs->proto_tcp_blocked))
		return true;

	for (i = 0; i < old_rs->n_doms; i++) {
		const struct dpi_dom_rule *r = &old_rs->doms[i];
		const struct dpi_dom_rule *nr;

		if (!dpi_dom_rule_is_blocked(old_rs, r))
			continue;
		nr = dpi_lookup_domain_suffix(new_rs, r->domain, r->dom_len);
		if (!nr || !dpi_dom_rule_is_blocked(new_rs, nr))
			return true;
	}

	for (i = 0; i < old_rs->n_sigs; i++) {
		const struct dpi_sig_rule *os = &old_rs->sigs[i];
		bool os_blk = os->blocked ||
			      (os->audit_grp > 0 && os->audit_grp <= DPI_AUDIT_GRP_MAX &&
			       !!(old_rs->block_grp_mask & BIT(os->audit_grp)));
		bool found = false;

		if (!os_blk)
			continue;
		for (j = 0; j < new_rs->n_sigs; j++) {
			const struct dpi_sig_rule *ns = &new_rs->sigs[j];
			bool ns_blk = ns->blocked ||
				      (ns->audit_grp > 0 && ns->audit_grp <= DPI_AUDIT_GRP_MAX &&
				       !!(new_rs->block_grp_mask & BIT(ns->audit_grp)));

			if (!ns_blk)
				continue;
			if (ns->proto == os->proto &&
			    ns->port_min == os->port_min &&
			    ns->port_max == os->port_max &&
			    ns->min_len == os->min_len &&
			    ns->max_len == os->max_len &&
			    ns->n_bytes == os->n_bytes &&
			    ns->lit_len == os->lit_len &&
			    memcmp(ns->bytes, os->bytes,
				   os->n_bytes * sizeof(os->bytes[0])) == 0 &&
			    memcmp(ns->literal, os->literal, os->lit_len) == 0) {
				found = true;
				break;
			}
		}
		if (!found)
			return true;
	}
	return false;
}

struct dpi_ct_sweep_ctx {
	u8 cur_epoch;
	bool clear_stale_blocked;
	bool clear_done;
};

/*
 * Invoked under nf_conntrack bucket spinlock by nf_ct_iterate_cleanup_net().
 * Must never acquire dpi_flow_lock; performs only lock-free cmpxchg ct->mark
 * sanitization and always returns 0 so no conntrack entries are deleted.
 */
static int dpi_ct_rebind_sweep_cb(struct nf_conn *ct, void *data)
{
#ifdef CONFIG_NF_CONNTRACK_MARK
	const struct dpi_ct_sweep_ctx *ctx = data;
	u32 mark = READ_ONCE(ct->mark);

	if (ctx->clear_stale_blocked && dpi_ct_is_blocked_mark(mark) &&
	    dpi_ct_blocked_epoch(mark) != ctx->cur_epoch)
		dpi_ct_mark_update(ct, 0, DPI_MARK_BLOCKED_MASK);
	if (ctx->clear_done && (mark & DPI_MARK_DONE))
		dpi_ct_mark_update(ct, 0, DPI_MARK_DONE);
#endif
	return 0;
}

/* Re-evaluate active flows' audit/rate-limit group and block state after an atomic ruleset commit. */
void dpi_rebind_flows_ruleset(const struct dpi_ruleset *old_rs,
			      const struct dpi_ruleset *rs)
{
	bool blocks_removed;
	bool old_had_blocks;
	bool new_has_blocks;
	u8 cur_epoch;
	u32 bkt, i;

	if (!rs)
		return;

	old_had_blocks = dpi_ruleset_has_blocks(old_rs);
	new_has_blocks = dpi_ruleset_has_blocks(rs);
	blocks_removed = dpi_ruleset_removed_blocks(old_rs, rs);

	spin_lock_bh(&dpi_flow_lock);
	dpi_active_gen = rs->gen;
	if (blocks_removed) {
		dpi_block_epoch = (u8)((dpi_block_epoch % 7U) + 1U);
		WRITE_ONCE(dpi_block_epoch, dpi_block_epoch);
	}
	cur_epoch = dpi_block_epoch;

	for (bkt = 0; bkt < DPI_FLOW_HASH_BUCKETS; bkt++) {
		struct dpi_flow_entry *fe;

		hlist_for_each_entry(fe, &dpi_flow_ht[bkt], hnode) {
			bool was_blocked = !!(fe->flags & DPI_FFLAG_BLOCKED);
			bool is_manual = !!(fe->flags & DPI_FFLAG_MANUAL);
			bool now_blocked = false;
			bool dom_matched = false;
			u16 prev_app_slot = fe->app_slot;
			u8 matched_cos = is_manual ? fe->manual_cos : DPI_COS_AUDIT;

			if (fe->flags & DPI_FFLAG_BT) {
				fe->audit_grp = DPI_AUDIT_GRP_BT;
				now_blocked = !!(rs->block_grp_mask & BIT(DPI_AUDIT_GRP_BT));
				matched_cos = READ_ONCE(dpi_cfg.bt_cos);
			} else if (fe->source == DPI_SRC_ELEPHANT) {
				fe->audit_grp = DPI_AUDIT_GRP_ELEPHANT;
				now_blocked = !!(rs->block_grp_mask & BIT(DPI_AUDIT_GRP_ELEPHANT));
				matched_cos = READ_ONCE(dpi_cfg.elephant_cos);
			} else if (fe->source == DPI_SRC_PPS_GUARD) {
				if (rs->block_grp_mask & BIT(DPI_AUDIT_GRP_PPS))
					now_blocked = true;
				matched_cos = READ_ONCE(dpi_cfg.pps_guard_cos);
			}

			/*
			 * Always evaluate domain, port-signature, and OAF app-slot
			 * blocks even for BT, Elephant, manual, or PPS-guard flows so
			 * newly added bdom/bsig/bgrp rules cannot be bypassed.
			 */
			if (fe->host[0]) {
				const struct dpi_dom_rule *dr;

				dr = dpi_lookup_domain_suffix(rs, fe->host, strlen(fe->host));
				if (dr) {
					bool dr_blk = dpi_dom_rule_is_blocked(rs, dr);

					dom_matched = true;
					if (dr_blk) {
						now_blocked = true;
						fe->audit_grp = dr->audit_grp;
						fe->app_slot = dr->app_slot;
					} else if (!(fe->flags & DPI_FFLAG_BT) &&
						   fe->source != DPI_SRC_ELEPHANT &&
						   fe->source != DPI_SRC_PPS_GUARD) {
						fe->audit_grp = dr->audit_grp;
						fe->app_slot = dr->app_slot;
						if (!is_manual)
							matched_cos = dr->cos;
					}
				} else if (!(fe->flags & DPI_FFLAG_BT) &&
					   fe->source != DPI_SRC_ELEPHANT &&
					   fe->source != DPI_SRC_PPS_GUARD) {
					if (fe->audit_grp > 0 && fe->audit_grp < DPI_AUDIT_GRP_BT)
						fe->audit_grp = DPI_AUDIT_GRP_OTHER;
					fe->app_slot = 0;
				}
			}

			if (!now_blocked) {
				u16 sp = ntohs(fe->key.sport);
				u16 dp = ntohs(fe->key.dport);
				bool matched = false;
				const struct dpi_sig_rule *best_sig = NULL;

				for (i = 0; i < rs->n_sigs; i++) {
					const struct dpi_sig_rule *sr = &rs->sigs[i];
					bool is_oaf = !!(sr->n_bytes || sr->lit_len ||
							 sr->min_len || sr->max_len);
					bool hit = false;

					if (sr->proto && sr->proto != fe->key.proto)
						continue;
					if (is_oaf) {
						/* Re-evaluate only genuine OAF flows matching app_slot & port/proto */
						if (fe->source == DPI_SRC_OAF_BYTES &&
						    prev_app_slot != 0 &&
						    sr->app_slot == prev_app_slot &&
						    ((!sr->port_min && !sr->port_max) ||
						     (dp >= sr->port_min && dp <= sr->port_max) ||
						     (sp >= sr->port_min && sp <= sr->port_max)))
							hit = true;
					} else {
						if (!sr->port_min && !sr->port_max)
							continue;
						if ((dp >= sr->port_min && dp <= sr->port_max) ||
						    (sp >= sr->port_min && sp <= sr->port_max))
							hit = true;
					}

					if (!hit)
						continue;
					if (sr->blocked != 0 ||
					    (sr->audit_grp > 0 &&
					     sr->audit_grp <= DPI_AUDIT_GRP_MAX &&
					     (rs->block_grp_mask & BIT(sr->audit_grp)))) {
						best_sig = sr;
						now_blocked = true;
						matched = true;
						break;
					}
					if ((!dom_matched ||
					     (sr->is_limit && (sr->port_min || sr->port_max) &&
					      sr->audit_grp > 10 && fe->audit_grp <= 10)) &&
					    !best_sig) {
						best_sig = sr;
						matched = true;
					}
				}
				if (best_sig && now_blocked) {
					fe->audit_grp = best_sig->audit_grp;
					fe->app_slot = best_sig->app_slot;
				} else if (best_sig &&
					   (!dom_matched ||
					    (best_sig->is_limit &&
					     (best_sig->port_min || best_sig->port_max) &&
					     best_sig->audit_grp > 10 && fe->audit_grp <= 10)) &&
					   !(fe->flags & DPI_FFLAG_BT) &&
					   fe->source != DPI_SRC_ELEPHANT &&
					   fe->source != DPI_SRC_PPS_GUARD) {
					fe->audit_grp = best_sig->audit_grp;
					fe->app_slot = best_sig->app_slot;
					if (!dom_matched && !is_manual)
						matched_cos = best_sig->cos;
				}
				if (!now_blocked && !dom_matched && !matched &&
				    !(fe->flags & (DPI_FFLAG_BT | DPI_FFLAG_MANUAL | DPI_FFLAG_EXEMPT)) &&
				    fe->source != DPI_SRC_ELEPHANT &&
				    fe->source != DPI_SRC_PPS_GUARD &&
				    !(fe->p2p_flags & DPI_P2P_SRTP) &&
				    !dpi_is_critical_proto_port(fe->key.proto, sp, dp)) {
					u8 fb_grp = 0;
					u16 fb_app = 0;
					bool fb_blk = false;

					if (fe->key.proto == IPPROTO_UDP) {
						fb_grp = rs->proto_udp_grp;
						fb_app = rs->proto_udp_app_slot;
						fb_blk = rs->proto_udp_blocked ||
							 (fb_grp > 0 && fb_grp <= DPI_AUDIT_GRP_MAX &&
							  !!(rs->block_grp_mask & BIT(fb_grp)));
					} else if (fe->key.proto == IPPROTO_TCP) {
						fb_grp = rs->proto_tcp_grp;
						fb_app = rs->proto_tcp_app_slot;
						fb_blk = rs->proto_tcp_blocked ||
							 (fb_grp > 0 && fb_grp <= DPI_AUDIT_GRP_MAX &&
							  !!(rs->block_grp_mask & BIT(fb_grp)));
					}

					if (fb_blk) {
						now_blocked = true;
						fe->audit_grp = fb_grp;
						fe->app_slot = fb_app;
						if (fe->source == DPI_SRC_NONE)
							fe->source = DPI_SRC_PORT_SIG;
						matched = true;
					} else if (fb_grp > 0) {
						fe->audit_grp = fb_grp;
						fe->app_slot = fb_app;
						if (fe->source == DPI_SRC_NONE)
							fe->source = DPI_SRC_PORT_SIG;
						matched = true;
					}
				}
				if (!dom_matched && !matched &&
				    !(fe->flags & DPI_FFLAG_BT) &&
				    fe->source != DPI_SRC_ELEPHANT &&
				    fe->source != DPI_SRC_PPS_GUARD &&
				    (fe->source == DPI_SRC_PORT_SIG ||
				     fe->source == DPI_SRC_OAF_BYTES)) {
					if (fe->audit_grp > 0 && fe->audit_grp < DPI_AUDIT_GRP_BT)
						fe->audit_grp = DPI_AUDIT_GRP_OTHER;
					fe->app_slot = 0;
					if (fe->source == DPI_SRC_PORT_SIG)
						fe->source = DPI_SRC_NONE;
				}
			}

			if (is_manual && fe->audit_grp > 0 &&
			    fe->audit_grp <= DPI_AUDIT_GRP_MAX &&
			    (rs->block_grp_mask & BIT(fe->audit_grp)))
				now_blocked = true;

			if (now_blocked) {
				fe->flags |= DPI_FFLAG_BLOCKED;
				fe->flags &= ~DPI_FFLAG_DONE;
				fe->cos = DPI_COS_BLOCK;
				/* Stamp current block epoch in ct->mark and clear DPI_MARK_DONE */
				dpi_update_ct_mark_by_key(&fe->key,
							  DPI_MARK_BLOCKED_VAL(cur_epoch),
							  DPI_MARK_BLOCKED_MASK);
			} else if (was_blocked) {
				u8 restore_cos = is_manual ? fe->manual_cos : matched_cos;
				u32 set_bits = 0, clear_bits = DPI_MARK_BLOCKED_MASK;

				fe->flags &= ~DPI_FFLAG_BLOCKED;
				if (fe->flags & DPI_FFLAG_MAC_BLOCKED) {
					fe->flags &= ~DPI_FFLAG_DONE;
					fe->cos = DPI_COS_BLOCK;
					dpi_update_ct_mark_by_key(&fe->key,
								  DPI_MARK_BLOCKED_VAL(cur_epoch),
								  DPI_MARK_BLOCKED_MASK);
				} else {
					fe->cos = (restore_cos <= 7) ? restore_cos : DPI_COS_AUDIT;
					if ((fe->flags & DPI_FFLAG_L7_SEEN) &&
					    !dpi_grp_is_rate_limited(fe->audit_grp) &&
					    !(fe->has_mac && dpi_host_mac_is_limited(fe->lan_mac))) {
						fe->flags |= DPI_FFLAG_DONE;
						set_bits |= DPI_MARK_DONE;
					}
					if (restore_cos <= 7 && (is_manual || READ_ONCE(dpi_cfg.enabled))) {
						fe->flags |= DPI_FFLAG_COS_VALID;
						set_bits |= DPI_MARK_COS_VALID |
							    ((u32)(restore_cos & 0x7) << DPI_MARK_COS_SHIFT);
					} else {
						fe->flags &= ~DPI_FFLAG_COS_VALID;
					}
					dpi_update_ct_mark_by_key(&fe->key, set_bits, clear_bits);
				}
			} else if (blocks_removed && (fe->flags & DPI_FFLAG_MAC_BLOCKED)) {
				/* Keep active MAC-blocked flows synced to the cycled block epoch */
				dpi_update_ct_mark_by_key(&fe->key,
							  DPI_MARK_BLOCKED_VAL(cur_epoch),
							  DPI_MARK_BLOCKED_MASK);
			}
		}
	}
	spin_unlock_bh(&dpi_flow_lock);

	/*
	 * Sweep conntrack table lock-freely outside dpi_flow_lock:
	 *  - On block removal: clear any stale evicted DPI_MARK_BLOCKED marks
	 *    from older epochs immediately so 7-epoch wraparound can never
	 *    resurrect a previously unblocked idle flow.
	 *  - On 0 -> >0 blocks transition: clear stale DPI_MARK_DONE marks
	 *    (e.g. stamped when dpi=0/audit=0) so pre-existing flows evaluate
	 *    newly enabled port bsig rules after offload flush.
	 */
	if (blocks_removed || (!old_had_blocks && new_has_blocks)) {
		struct dpi_ct_sweep_ctx sweep = {
			.cur_epoch = cur_epoch,
			.clear_stale_blocked = blocks_removed,
			.clear_done = (!old_had_blocks && new_has_blocks),
		};
		struct nf_ct_iter_data iter_data = {
			.net = &init_net,
			.data = &sweep,
		};

		nf_ct_iterate_cleanup_net(dpi_ct_rebind_sweep_cb, &iter_data);
	}
}

static struct dpi_blocked_mac_entry *dpi_find_blocked_mac_locked(const u8 *mac)
{
	u32 i;

	if (!mac)
		return NULL;
	for (i = 0; i < dpi_blocked_mac_count && i < DPI_MAX_BLOCKED_MACS; i++) {
		if (ether_addr_equal(dpi_blocked_macs[i].mac, mac))
			return &dpi_blocked_macs[i];
	}
	return NULL;
}

/*
 * Atomically replace the active per-device silent-blackhole MAC list (<1 ms).
 * Immediately marks matching active flows (preventing hardware re-offload),
 * bumps dpi_block_epoch on removals, sweeps conntrack, and flushes HW flowtable.
 */
void dpi_set_blocked_macs(const u8 (*macs)[6], u32 count)
{
	struct dpi_blocked_mac_entry next[DPI_MAX_BLOCKED_MACS];
	u32 next_cnt = 0;
	u32 i, j, bkt;
	bool old_had_macs, new_has_macs;
	bool any_added = false, any_removed = false;
	u8 cur_epoch;

	if (count > DPI_MAX_BLOCKED_MACS)
		count = DPI_MAX_BLOCKED_MACS;

	spin_lock_bh(&dpi_flow_lock);
	old_had_macs = (dpi_blocked_mac_count > 0);
	for (i = 0; i < count; i++) {
		bool dup = false;
		struct dpi_blocked_mac_entry *prev;

		for (j = 0; j < next_cnt; j++) {
			if (ether_addr_equal(next[j].mac, macs[i])) {
				dup = true;
				break;
			}
		}
		if (dup)
			continue;
		ether_addr_copy(next[next_cnt].mac, macs[i]);
		prev = dpi_find_blocked_mac_locked(macs[i]);
		if (prev) {
			next[next_cnt].blocked_pkts = prev->blocked_pkts;
			next[next_cnt].blocked_bytes = prev->blocked_bytes;
		} else {
			next[next_cnt].blocked_pkts = 0;
			next[next_cnt].blocked_bytes = 0;
			any_added = true;
		}
		next_cnt++;
	}
	for (i = 0; i < dpi_blocked_mac_count && i < DPI_MAX_BLOCKED_MACS; i++) {
		bool kept = false;

		for (j = 0; j < next_cnt; j++) {
			if (ether_addr_equal(dpi_blocked_macs[i].mac, next[j].mac)) {
				kept = true;
				break;
			}
		}
		if (!kept) {
			any_removed = true;
			break;
		}
	}

	memcpy(dpi_blocked_macs, next, next_cnt * sizeof(next[0]));
	WRITE_ONCE(dpi_blocked_mac_count, next_cnt);
	new_has_macs = (next_cnt > 0);

	if (any_removed) {
		dpi_block_epoch = (u8)((dpi_block_epoch % 7U) + 1U);
		WRITE_ONCE(dpi_block_epoch, dpi_block_epoch);
	}
	cur_epoch = dpi_block_epoch;

	if (any_added || any_removed) {
		for (bkt = 0; bkt < DPI_FLOW_HASH_BUCKETS; bkt++) {
			struct dpi_flow_entry *fe;

			hlist_for_each_entry(fe, &dpi_flow_ht[bkt], hnode) {
				bool was_mblk = !!(fe->flags & DPI_FFLAG_MAC_BLOCKED);
				bool now_mblk = fe->has_mac && (dpi_find_blocked_mac_locked(fe->lan_mac) != NULL);

				if (now_mblk) {
					fe->flags |= DPI_FFLAG_MAC_BLOCKED;
					fe->flags &= ~DPI_FFLAG_DONE;
					dpi_update_ct_mark_by_key(&fe->key,
								  DPI_MARK_BLOCKED_VAL(cur_epoch),
								  DPI_MARK_BLOCKED_MASK);
				} else if (was_mblk) {
					fe->flags &= ~DPI_FFLAG_MAC_BLOCKED;
					if (fe->flags & DPI_FFLAG_BLOCKED) {
						dpi_update_ct_mark_by_key(&fe->key,
									  DPI_MARK_BLOCKED_VAL(cur_epoch),
									  DPI_MARK_BLOCKED_MASK);
					} else {
						u32 set_bits = 0;

						if ((fe->flags & DPI_FFLAG_L7_SEEN) &&
						    !dpi_grp_is_rate_limited(fe->audit_grp) &&
						    !(fe->has_mac && dpi_host_mac_is_limited(fe->lan_mac))) {
							fe->flags |= DPI_FFLAG_DONE;
							set_bits |= DPI_MARK_DONE;
						}
						if ((fe->flags & DPI_FFLAG_COS_VALID) && fe->cos <= 7)
							set_bits |= DPI_MARK_COS_VALID |
								    ((u32)(fe->cos & 0x7) << DPI_MARK_COS_SHIFT);
						dpi_update_ct_mark_by_key(&fe->key, set_bits, DPI_MARK_BLOCKED_MASK);
					}
				} else if (any_removed && (fe->flags & DPI_FFLAG_BLOCKED)) {
					dpi_update_ct_mark_by_key(&fe->key,
								  DPI_MARK_BLOCKED_VAL(cur_epoch),
								  DPI_MARK_BLOCKED_MASK);
				}
			}
		}
	}
	spin_unlock_bh(&dpi_flow_lock);

	if (any_removed || (!old_had_macs && new_has_macs)) {
		struct dpi_ct_sweep_ctx sweep = {
			.cur_epoch = cur_epoch,
			.clear_stale_blocked = any_removed,
			.clear_done = (!old_had_macs && new_has_macs),
		};
		struct nf_ct_iter_data iter_data = {
			.net = &init_net,
			.data = &sweep,
		};

		nf_ct_iterate_cleanup_net(dpi_ct_rebind_sweep_cb, &iter_data);
	}
	if (any_added || any_removed)
		nf_flow_table_cleanup(NULL);
}

/* ---------------------------------------------------------------------- */
/* Per-group app rate limiter & per-host MAC token-bucket rate limiter    */
/* ---------------------------------------------------------------------- */

static inline u64 dpi_tb_burst(u32 kbps)
{
	u64 rate_bps = (u64)kbps * 125ULL;

	return clamp_t(u64, div_u64(rate_bps, 5U), 32768ULL, 2ULL * 1024U * 1024U);
}

static bool dpi_tb_consume(u64 *tokens, u64 *last_ns, u32 kbps,
			   u32 pkt_len, u64 now_ns)
{
	u64 rate_bps, burst, delta_ns, added;

	if (kbps == 0)
		return true;

	rate_bps = (u64)kbps * 125ULL;
	burst = clamp_t(u64, div_u64(rate_bps, 5U), 32768ULL, 2ULL * 1024U * 1024U);

	if (*last_ns == 0) {
		*tokens = burst;
		*last_ns = now_ns;
	} else if (now_ns > *last_ns) {
		delta_ns = now_ns - *last_ns;
		if (delta_ns >= NSEC_PER_SEC) {
			*tokens = burst;
			*last_ns = now_ns;
		} else {
			/* delta_ns < 1e9 and rate_bps <= 1.25e9 -> product <= 1.25e18 < U64_MAX */
			added = div_u64(delta_ns * rate_bps, NSEC_PER_SEC);
			if (added > 0) {
				if (*tokens + added >= burst) {
					*tokens = burst;
					*last_ns = now_ns;
				} else {
					*tokens += added;
					*last_ns += div_u64(added * NSEC_PER_SEC, (u32)rate_bps);
				}
			}
		}
	}

	if (*tokens >= pkt_len) {
		*tokens -= pkt_len;
		return true;
	}
	/* Allow an oversized GRO/GSO packet once the bucket is full to avoid stalling. */
	if (unlikely(pkt_len > burst && *tokens >= burst)) {
		*tokens = 0;
		return true;
	}
	return false;
}

bool dpi_grp_is_rate_limited(u8 grp)
{
	return grp > 0 && grp <= DPI_AUDIT_GRP_MAX &&
	       !!((u32)atomic_read(&dpi_rate_grp_mask) & BIT(grp));
}

u32 dpi_active_group_rate_count(void)
{
	return hweight32((u32)atomic_read(&dpi_rate_grp_mask));
}

bool dpi_hw_acnt_g0_active(void)
{
	return READ_ONCE(dpi_acnt_registered) && READ_ONCE(dpi_acnt_g0_slots) >= 62U;
}

bool dpi_hw_acnt_g2_active(void)
{
	return READ_ONCE(dpi_acnt_registered) && READ_ONCE(dpi_acnt_g2_slots) >= 126U;
}

void dpi_hw_acnt_get_caps(u32 *g0_slots, u32 *g1_slots, u32 *g2_slots)
{
	if (g0_slots)
		*g0_slots = READ_ONCE(dpi_acnt_g0_slots);
	if (g1_slots)
		*g1_slots = READ_ONCE(dpi_acnt_g1_slots);
	if (g2_slots)
		*g2_slots = READ_ONCE(dpi_acnt_g2_slots);
}

int dpi_hw_acnt_read_all(u8 grp, u16 idx, u64 *packets, u64 *bytes)
{
#ifdef AIROHA_SOC_BUS_HAS_ACNT
	return airoha_qdma_acnt_read_all(grp, idx, packets, bytes);
#else
	if (packets)
		*packets = 0;
	if (bytes)
		*bytes = 0;
	return -ENODEV;
#endif
}

int dpi_hw_acnt_clear_all(u8 grp, u16 idx)
{
#ifdef AIROHA_SOC_BUS_HAS_ACNT
	return airoha_qdma_acnt_clear_all(grp, idx);
#else
	return -ENODEV;
#endif
}

static void dpi_hw_acnt_clear_g0_all(void)
{
	u16 i;

	if (!dpi_hw_acnt_g0_active())
		return;
	for (i = 0; i < (u16)(DPI_AUDIT_GRP_MAX * 2U); i++)
		dpi_hw_acnt_clear_all(0, i);
}

static int dpi_hw_host_get_or_alloc_locked(const u8 *mac)
{
	int i, free_slot = -1, lru_slot = 0;
	bool have_lru = false;
	unsigned long oldest = 0;
	unsigned long now = jiffies;

	for (i = 0; i < (int)DPI_HW_HOST_SLOTS; i++) {
		struct dpi_hw_host_entry *h = &dpi_hw_hosts[i];

		if (h->used) {
			if (ether_addr_equal(h->mac, mac)) {
				h->last_jiffies = now;
				return i;
			}
			if (!have_lru || time_before(h->last_jiffies, oldest)) {
				oldest = h->last_jiffies;
				lru_slot = i;
				have_lru = true;
			}
		} else if (free_slot < 0) {
			free_slot = i;
		}
	}

	i = (free_slot >= 0) ? free_slot : lru_slot;
	dpi_hw_hosts[i].used = true;
	ether_addr_copy(dpi_hw_hosts[i].mac, mac);
	dpi_hw_hosts[i].last_jiffies = now;
	dpi_hw_hosts[i].cpu_ul_pkts = 0;
	dpi_hw_hosts[i].cpu_ul_bytes = 0;
	dpi_hw_hosts[i].cpu_dl_pkts = 0;
	dpi_hw_hosts[i].cpu_dl_bytes = 0;
	dpi_hw_hosts[i].ext_ul_pkts = 0;
	dpi_hw_hosts[i].ext_ul_bytes = 0;
	dpi_hw_hosts[i].ext_dl_pkts = 0;
	dpi_hw_hosts[i].ext_dl_bytes = 0;
	if (READ_ONCE(dpi_acnt_g2_slots) >= 126U) {
		dpi_hw_acnt_clear_all(2, (u16)i);
		dpi_hw_acnt_clear_all(2, (u16)(DPI_HW_HOST_SLOTS + (u32)i));
	}
	return i;
}

#ifdef AIROHA_SOC_BUS_HAS_ACNT
static int dpi_hw_host_get_or_alloc_slot(const u8 *mac)
{
	int slot;

	if (!mac || !is_valid_ether_addr(mac))
		return -1;

	spin_lock_bh(&dpi_hw_hosts_lock);
	slot = dpi_hw_host_get_or_alloc_locked(mac);
	spin_unlock_bh(&dpi_hw_hosts_lock);
	return slot;
}
#endif

static void dpi_hw_host_record_cpu_pkt(const u8 *mac, bool is_ul, u32 pkt_len)
{
	int slot;

	if (!mac || !is_valid_ether_addr(mac))
		return;

	spin_lock_bh(&dpi_hw_hosts_lock);
	slot = dpi_hw_host_get_or_alloc_locked(mac);
	if (slot >= 0) {
		struct dpi_hw_host_entry *h = &dpi_hw_hosts[slot];

		if (is_ul) {
			h->cpu_ul_pkts++;
			h->cpu_ul_bytes += pkt_len;
		} else {
			h->cpu_dl_pkts++;
			h->cpu_dl_bytes += pkt_len;
		}
	}
	spin_unlock_bh(&dpi_hw_hosts_lock);
}

void dpi_hw_hosts_clear(void)
{
	u16 i;

	spin_lock_bh(&dpi_hw_hosts_lock);
	memset(dpi_hw_hosts, 0, sizeof(dpi_hw_hosts));
	if (dpi_hw_acnt_g2_active()) {
		for (i = 0; i < (u16)(DPI_HW_HOST_SLOTS * 2U); i++)
			dpi_hw_acnt_clear_all(2, i);
	}
	spin_unlock_bh(&dpi_hw_hosts_lock);
}

void dpi_hw_hosts_reset_counters(void)
{
	u16 i;

	spin_lock_bh(&dpi_hw_hosts_lock);
	for (i = 0; i < (u16)DPI_HW_HOST_SLOTS; i++) {
		if (!dpi_hw_hosts[i].used)
			continue;
		dpi_hw_hosts[i].cpu_ul_pkts = 0;
		dpi_hw_hosts[i].cpu_ul_bytes = 0;
		dpi_hw_hosts[i].cpu_dl_pkts = 0;
		dpi_hw_hosts[i].cpu_dl_bytes = 0;
		dpi_hw_hosts[i].ext_ul_pkts = 0;
		dpi_hw_hosts[i].ext_ul_bytes = 0;
		dpi_hw_hosts[i].ext_dl_pkts = 0;
		dpi_hw_hosts[i].ext_dl_bytes = 0;
	}
	if (dpi_hw_acnt_g2_active()) {
		for (i = 0; i < (u16)(DPI_HW_HOST_SLOTS * 2U); i++)
			dpi_hw_acnt_clear_all(2, i);
	}
	spin_unlock_bh(&dpi_hw_hosts_lock);
}

void dpi_group_clear_all(void)
{
	u32 g;

	for (g = 1; g <= DPI_AUDIT_GRP_MAX; g++) {
		struct dpi_group_entry *e = &dpi_groups[g];

		spin_lock_bh(&e->lock);
		e->label[0] = '\0';
		e->ul_kbps = 0;
		e->dl_kbps = 0;
		e->ul_tokens = 0;
		e->ul_last_ns = 0;
		e->dl_tokens = 0;
		e->dl_last_ns = 0;
		e->ul_pkts = 0;
		e->ul_bytes = 0;
		e->ul_drops = 0;
		e->dl_pkts = 0;
		e->dl_bytes = 0;
		e->dl_drops = 0;
		e->ext_ul_pkts = 0;
		e->ext_ul_bytes = 0;
		e->ext_dl_pkts = 0;
		e->ext_dl_bytes = 0;
		spin_unlock_bh(&e->lock);
	}
	atomic_set(&dpi_rate_grp_mask, 0);
	dpi_hw_acnt_clear_g0_all();
}

void dpi_group_clear_rates(void)
{
	u32 g;

	for (g = 1; g <= DPI_AUDIT_GRP_MAX; g++) {
		struct dpi_group_entry *e = &dpi_groups[g];

		spin_lock_bh(&e->lock);
		e->ul_kbps = 0;
		e->dl_kbps = 0;
		e->ul_tokens = 0;
		e->ul_last_ns = 0;
		e->dl_tokens = 0;
		e->dl_last_ns = 0;
		spin_unlock_bh(&e->lock);
	}
	atomic_set(&dpi_rate_grp_mask, 0);
}

void dpi_group_reset_counters(void)
{
	u32 g;

	for (g = 1; g <= DPI_AUDIT_GRP_MAX; g++) {
		struct dpi_group_entry *e = &dpi_groups[g];

		spin_lock_bh(&e->lock);
		e->ul_pkts = 0;
		e->ul_bytes = 0;
		e->ul_drops = 0;
		e->dl_pkts = 0;
		e->dl_bytes = 0;
		e->dl_drops = 0;
		e->ext_ul_pkts = 0;
		e->ext_ul_bytes = 0;
		e->ext_dl_pkts = 0;
		e->ext_dl_bytes = 0;
		spin_unlock_bh(&e->lock);
	}
	dpi_hw_acnt_clear_g0_all();
}

void dpi_group_set_label(u8 grp, const char *label)
{
	struct dpi_group_entry *e;
	size_t i, n;

	if (grp == 0 || grp > DPI_AUDIT_GRP_MAX || !label)
		return;

	e = &dpi_groups[grp];
	spin_lock_bh(&e->lock);
	if (strcmp(label, "-") == 0) {
		e->label[0] = '\0';
	} else {
		n = min_t(size_t, strlen(label), DPI_GROUP_LABEL_LEN - 1U);
		for (i = 0; i < n; i++) {
			unsigned char c = (unsigned char)label[i];

			e->label[i] = (c <= ' ' || c == 0x7f) ? '_' : (char)c;
		}
		e->label[n] = '\0';
	}
	spin_unlock_bh(&e->lock);
}

bool dpi_group_set_rate(u8 grp, u32 ul_kbps, u32 dl_kbps)
{
	struct dpi_group_entry *e;
	u32 old_ul, old_dl;
	u64 now_ns;

	if (grp == 0 || grp > DPI_AUDIT_GRP_MAX)
		return false;

	ul_kbps = min_t(u32, ul_kbps, DPI_MAX_RATE_KBPS);
	dl_kbps = min_t(u32, dl_kbps, DPI_MAX_RATE_KBPS);
	now_ns = ktime_get_ns();

	e = &dpi_groups[grp];
	spin_lock_bh(&e->lock);
	old_ul = e->ul_kbps;
	old_dl = e->dl_kbps;
	e->ul_kbps = ul_kbps;
	e->dl_kbps = dl_kbps;
	if (old_ul != ul_kbps) {
		e->ul_tokens = ul_kbps ? dpi_tb_burst(ul_kbps) : 0;
		e->ul_last_ns = ul_kbps ? now_ns : 0;
	}
	if (old_dl != dl_kbps) {
		e->dl_tokens = dl_kbps ? dpi_tb_burst(dl_kbps) : 0;
		e->dl_last_ns = dl_kbps ? now_ns : 0;
	}
	spin_unlock_bh(&e->lock);

	if (ul_kbps > 0 || dl_kbps > 0)
		atomic_or((int)BIT(grp), &dpi_rate_grp_mask);
	else
		atomic_and((int)~BIT(grp), &dpi_rate_grp_mask);

	return (ul_kbps > 0 || dl_kbps > 0) &&
	       (old_ul != ul_kbps || old_dl != dl_kbps);
}

static bool dpi_group_meter_pkt(u8 grp, bool is_ul, u32 pkt_len)
{
	struct dpi_group_entry *e;
	u64 now_ns;
	u32 kbps;
	bool ok = true;

	if (grp == 0 || grp > DPI_AUDIT_GRP_MAX)
		return true;

	e = &dpi_groups[grp];
	spin_lock_bh(&e->lock);
	kbps = is_ul ? e->ul_kbps : e->dl_kbps;
	if (kbps > 0) {
		now_ns = ktime_get_ns();
		if (is_ul)
			ok = dpi_tb_consume(&e->ul_tokens, &e->ul_last_ns,
					    kbps, pkt_len, now_ns);
		else
			ok = dpi_tb_consume(&e->dl_tokens, &e->dl_last_ns,
					    kbps, pkt_len, now_ns);
		if (!ok) {
			if (is_ul)
				e->ul_drops++;
			else
				e->dl_drops++;
			spin_unlock_bh(&e->lock);
			return false;
		}
	}
	if (is_ul) {
		e->ul_pkts++;
		e->ul_bytes += pkt_len;
	} else {
		e->dl_pkts++;
		e->dl_bytes += pkt_len;
	}
	spin_unlock_bh(&e->lock);
	return true;
}

static struct dpi_host_limit_entry *dpi_host_lim_find_locked(const u8 *mac)
{
	u32 i;

	if (!mac)
		return NULL;
	for (i = 0; i < DPI_MAX_HOST_LIMITS; i++) {
		if (dpi_host_limits[i].used &&
		    ether_addr_equal(dpi_host_limits[i].mac, mac))
			return &dpi_host_limits[i];
	}
	return NULL;
}

static void dpi_host_lim_recount_locked(void)
{
	u32 i;
	int cnt = 0;

	for (i = 0; i < DPI_MAX_HOST_LIMITS; i++) {
		if (dpi_host_limits[i].used)
			cnt++;
	}
	atomic_set(&dpi_host_lim_count, cnt);
}

bool dpi_host_mac_is_limited(const u8 *mac)
{
	bool found;

	if (!mac || atomic_read(&dpi_host_lim_count) <= 0)
		return false;

	spin_lock_bh(&dpi_host_lim_lock);
	found = (dpi_host_lim_find_locked(mac) != NULL);
	spin_unlock_bh(&dpi_host_lim_lock);
	return found;
}

void dpi_host_limits_clear(void)
{
	spin_lock_bh(&dpi_host_lim_lock);
	memset(dpi_host_limits, 0, sizeof(dpi_host_limits));
	atomic_set(&dpi_host_lim_count, 0);
	spin_unlock_bh(&dpi_host_lim_lock);
}

void dpi_host_limits_reset_counters(void)
{
	u32 i;

	spin_lock_bh(&dpi_host_lim_lock);
	for (i = 0; i < DPI_MAX_HOST_LIMITS; i++) {
		if (!dpi_host_limits[i].used)
			continue;
		dpi_host_limits[i].tx_pkts = 0;
		dpi_host_limits[i].tx_bytes = 0;
		dpi_host_limits[i].tx_drops = 0;
		dpi_host_limits[i].rx_pkts = 0;
		dpi_host_limits[i].rx_bytes = 0;
		dpi_host_limits[i].rx_drops = 0;
	}
	spin_unlock_bh(&dpi_host_lim_lock);
}

void dpi_host_limits_reset_mac(const u8 *mac)
{
	struct dpi_host_limit_entry *h;

	if (!mac)
		return;

	spin_lock_bh(&dpi_host_lim_lock);
	h = dpi_host_lim_find_locked(mac);
	if (h) {
		h->tx_pkts = 0;
		h->tx_bytes = 0;
		h->tx_drops = 0;
		h->rx_pkts = 0;
		h->rx_bytes = 0;
		h->rx_drops = 0;
	}
	spin_unlock_bh(&dpi_host_lim_lock);
}

int dpi_host_limits_add(const u8 *mac, u32 up_kbps, u32 down_kbps,
			bool *need_teardown)
{
	struct dpi_host_limit_entry *h = NULL;
	u64 now_ns;
	u32 i;

	if (!mac)
		return -EINVAL;
	if (need_teardown)
		*need_teardown = false;

	up_kbps = min_t(u32, up_kbps, DPI_MAX_RATE_KBPS);
	down_kbps = min_t(u32, down_kbps, DPI_MAX_RATE_KBPS);
	if (up_kbps == 0 && down_kbps == 0) {
		dpi_host_limits_del(mac);
		return 0;
	}

	now_ns = ktime_get_ns();
	spin_lock_bh(&dpi_host_lim_lock);
	h = dpi_host_lim_find_locked(mac);
	if (!h) {
		for (i = 0; i < DPI_MAX_HOST_LIMITS; i++) {
			if (!dpi_host_limits[i].used) {
				h = &dpi_host_limits[i];
				memset(h, 0, sizeof(*h));
				h->used = true;
				ether_addr_copy(h->mac, mac);
				break;
			}
		}
		if (!h) {
			spin_unlock_bh(&dpi_host_lim_lock);
			return -ENOSPC;
		}
		h->up_kbps = up_kbps;
		h->down_kbps = down_kbps;
		h->tx_tokens = up_kbps ? dpi_tb_burst(up_kbps) : 0;
		h->tx_last_ns = up_kbps ? now_ns : 0;
		h->rx_tokens = down_kbps ? dpi_tb_burst(down_kbps) : 0;
		h->rx_last_ns = down_kbps ? now_ns : 0;
	} else {
		if (h->up_kbps != up_kbps) {
			h->tx_tokens = up_kbps ? dpi_tb_burst(up_kbps) : 0;
			h->tx_last_ns = up_kbps ? now_ns : 0;
		}
		if (h->down_kbps != down_kbps) {
			h->rx_tokens = down_kbps ? dpi_tb_burst(down_kbps) : 0;
			h->rx_last_ns = down_kbps ? now_ns : 0;
		}
		h->up_kbps = up_kbps;
		h->down_kbps = down_kbps;
	}
	dpi_host_lim_recount_locked();
	spin_unlock_bh(&dpi_host_lim_lock);

	if (need_teardown)
		*need_teardown = true;
	return 0;
}

void dpi_host_limits_del(const u8 *mac)
{
	struct dpi_host_limit_entry *h;

	if (!mac)
		return;

	spin_lock_bh(&dpi_host_lim_lock);
	h = dpi_host_lim_find_locked(mac);
	if (h) {
		memset(h, 0, sizeof(*h));
		dpi_host_lim_recount_locked();
	}
	spin_unlock_bh(&dpi_host_lim_lock);
}

/*
 * Returns:
 *   1 = MAC matched and packet admitted (counters updated; tokens deducted if rate > 0)
 *   0 = MAC not in host_limits table
 *  -1 = MAC matched and packet dropped (drop counter incremented)
 */
static int dpi_host_meter_pkt(const u8 *mac, bool is_ul, u32 pkt_len)
{
	struct dpi_host_limit_entry *h;
	u64 now_ns;
	u32 kbps;
	bool ok = true;

	spin_lock_bh(&dpi_host_lim_lock);
	h = dpi_host_lim_find_locked(mac);
	if (!h) {
		spin_unlock_bh(&dpi_host_lim_lock);
		return 0;
	}
	kbps = is_ul ? h->up_kbps : h->down_kbps;
	if (kbps > 0) {
		now_ns = ktime_get_ns();
		if (is_ul)
			ok = dpi_tb_consume(&h->tx_tokens, &h->tx_last_ns,
					    kbps, pkt_len, now_ns);
		else
			ok = dpi_tb_consume(&h->rx_tokens, &h->rx_last_ns,
					    kbps, pkt_len, now_ns);
		if (!ok) {
			if (is_ul)
				h->tx_drops++;
			else
				h->rx_drops++;
			spin_unlock_bh(&dpi_host_lim_lock);
			return -1;
		}
	}
	if (is_ul) {
		h->tx_pkts++;
		h->tx_bytes += pkt_len;
	} else {
		h->rx_pkts++;
		h->rx_bytes += pkt_len;
	}
	spin_unlock_bh(&dpi_host_lim_lock);
	return 1;
}

static void dpi_host_refund_pkt(const u8 *mac, bool is_ul, u32 pkt_len)
{
	struct dpi_host_limit_entry *h;
	u32 kbps;
	u64 burst;

	spin_lock_bh(&dpi_host_lim_lock);
	h = dpi_host_lim_find_locked(mac);
	if (h) {
		kbps = is_ul ? h->up_kbps : h->down_kbps;
		if (kbps > 0) {
			burst = dpi_tb_burst(kbps);
			if (is_ul)
				h->tx_tokens = min_t(u64, burst, h->tx_tokens + pkt_len);
			else
				h->rx_tokens = min_t(u64, burst, h->rx_tokens + pkt_len);
		}
		if (is_ul) {
			if (h->tx_pkts > 0)
				h->tx_pkts--;
			if (h->tx_bytes >= pkt_len)
				h->tx_bytes -= pkt_len;
		} else {
			if (h->rx_pkts > 0)
				h->rx_pkts--;
			if (h->rx_bytes >= pkt_len)
				h->rx_bytes -= pkt_len;
		}
	}
	spin_unlock_bh(&dpi_host_lim_lock);
}

static bool dpi_meter_pkt(const u8 *mac, bool host_active, u8 grp,
			  bool is_ul, u32 pkt_len)
{
	bool host_matched = false;

	if (host_active) {
		int hres = dpi_host_meter_pkt(mac, is_ul, pkt_len);

		if (hres < 0)
			return false;
		host_matched = (hres > 0);
	}
	if (grp > 0 && grp <= DPI_AUDIT_GRP_MAX) {
		if (!dpi_group_meter_pkt(grp, is_ul, pkt_len)) {
			if (host_matched)
				dpi_host_refund_pkt(mac, is_ul, pkt_len);
			return false;
		}
	}
	return true;
}

static void dpi_teardown_limited_flows(u32 grp_mask, bool match_hosts)
{
	u32 bkt;
	struct dpi_ct_sweep_ctx sweep = {
		.cur_epoch = 0,
		.clear_stale_blocked = false,
		.clear_done = true,
	};
	struct nf_ct_iter_data iter_data = {
		.net = &init_net,
		.data = &sweep,
	};

	if (!grp_mask && !match_hosts)
		return;

	spin_lock_bh(&dpi_flow_lock);
	for (bkt = 0; bkt < DPI_FLOW_HASH_BUCKETS; bkt++) {
		struct dpi_flow_entry *fe;

		hlist_for_each_entry(fe, &dpi_flow_ht[bkt], hnode) {
			bool hit = false;

			if (fe->flags & DPI_FFLAG_ANY_BLOCKED)
				continue;
			if (grp_mask && fe->audit_grp > 0 &&
			    fe->audit_grp <= DPI_AUDIT_GRP_MAX &&
			    (grp_mask & BIT(fe->audit_grp)))
				hit = true;
			if (!hit && match_hosts && fe->has_mac &&
			    dpi_host_mac_is_limited(fe->lan_mac))
				hit = true;
			if (hit) {
				fe->flags &= ~DPI_FFLAG_DONE;
				dpi_update_ct_mark_by_key(&fe->key, 0, DPI_MARK_DONE);
			}
		}
	}
	spin_unlock_bh(&dpi_flow_lock);

	/*
	 * Strip DPI_MARK_DONE across conntrack lock-freely so evicted flows or
	 * flows offloaded before MAC/group capture re-enter CPU once and bind.
	 */
	nf_ct_iterate_cleanup_net(dpi_ct_rebind_sweep_cb, &iter_data);
	nf_flow_table_cleanup(NULL);
}

void dpi_teardown_rate_limited_flows(u32 grp_mask)
{
	dpi_teardown_limited_flows(grp_mask, false);
}

void dpi_teardown_host_limited_flows(void)
{
	dpi_teardown_limited_flows(0, true);
}

u32 dpi_tuple_hash(const struct dpi_tuple_key *key)
{
	return jhash(key, sizeof(*key), dpi_hash_seed);
}

struct dpi_flow_entry *dpi_flow_lookup_locked(const struct dpi_tuple_key *key, u32 hash)
{
	struct dpi_flow_entry *fe;
	u32 bkt = hash & (DPI_FLOW_HASH_BUCKETS - 1);

	hlist_for_each_entry(fe, &dpi_flow_ht[bkt], hnode) {
		if (fe->hash == hash && memcmp(&fe->key, key, sizeof(*key)) == 0)
			return fe;
	}
	return NULL;
}

static bool dpi_tuple_from_ct(const struct nf_conntrack_tuple *ct_tuple,
			      struct dpi_tuple_key *out)
{
	memset(out, 0, sizeof(*out));
	out->proto = ct_tuple->dst.protonum;
	out->sport = ct_tuple->src.u.all;
	out->dport = ct_tuple->dst.u.all;
	if (ct_tuple->src.l3num == NFPROTO_IPV4) {
		out->family = AF_INET;
		out->ip.v4.src = ct_tuple->src.u3.ip;
		out->ip.v4.dst = ct_tuple->dst.u3.ip;
		return true;
	}
	if (ct_tuple->src.l3num == NFPROTO_IPV6) {
		out->family = AF_INET6;
		out->ip.v6.src = ct_tuple->src.u3.in6;
		out->ip.v6.dst = ct_tuple->dst.u3.in6;
		return true;
	}
	return false;
}

static bool dpi_tuple_is_reverse(const struct dpi_tuple_key *a,
				 const struct dpi_tuple_key *b)
{
	if (a->family != b->family || a->proto != b->proto ||
	    a->sport != b->dport || a->dport != b->sport)
		return false;
	if (a->family == AF_INET)
		return a->ip.v4.src == b->ip.v4.dst && a->ip.v4.dst == b->ip.v4.src;
	return ipv6_addr_equal(&a->ip.v6.src, &b->ip.v6.dst) &&
	       ipv6_addr_equal(&a->ip.v6.dst, &b->ip.v6.src);
}

static void dpi_flow_evict_scan_window(u32 base_bkt,
				       struct dpi_flow_entry **oldest,
				       struct dpi_flow_entry **oldest_blocked)
{
	u32 i;

	for (i = 0; i < 16; i++) {
		u32 bkt = (base_bkt + i) & (DPI_FLOW_HASH_BUCKETS - 1);
		struct dpi_flow_entry *fe;

		hlist_for_each_entry(fe, &dpi_flow_ht[bkt], hnode) {
			if (fe->flags & DPI_FFLAG_BLOCKED) {
				if (!*oldest_blocked ||
				    time_before(fe->last_jiffies, (*oldest_blocked)->last_jiffies))
					*oldest_blocked = fe;
				continue;
			}
			if (!*oldest || time_before(fe->last_jiffies, (*oldest)->last_jiffies))
				*oldest = fe;
		}
	}
}

static void dpi_flow_evict_one_locked(u32 start_bkt)
{
	struct dpi_flow_entry *oldest = NULL;
	struct dpi_flow_entry *oldest_blocked = NULL;

	/*
	 * Prefer evicting non-blocked entries across the table before ever
	 * falling back to evicting a blocked entry so active blocked flows
	 * remain tracked in dpi_flow_ht for accurate selective unblock/stats.
	 */
	dpi_flow_evict_scan_window(start_bkt, &oldest, &oldest_blocked);
	if (!oldest) {
		u32 tries;

		for (tries = 0; tries < DPI_FLOW_HASH_BUCKETS / 16; tries++) {
			u32 cur = dpi_evict_cursor;

			dpi_evict_cursor = (cur + 16) & (DPI_FLOW_HASH_BUCKETS - 1);
			dpi_flow_evict_scan_window(cur, &oldest, &oldest_blocked);
			if (oldest)
				break;
		}
	}

	if (!oldest)
		oldest = oldest_blocked;

	if (oldest) {
		if (!(oldest->flags & DPI_FFLAG_BLOCKED))
			dpi_update_ct_mark_by_key(&oldest->key, 0, DPI_MARK_DONE);
		dpi_flow_remove_locked(oldest);
	}
}

struct dpi_flow_entry *dpi_flow_upsert_locked(const struct dpi_tuple_key *key, u32 hash)
{
	struct dpi_flow_entry *fe = dpi_flow_lookup_locked(key, hash);
	u32 bkt = hash & (DPI_FLOW_HASH_BUCKETS - 1);

	if (fe)
		return fe;

	if (dpi_flow_count >= DPI_MAX_FLOWS) {
		dpi_flow_evict_one_locked(bkt);
		if (dpi_flow_count >= DPI_MAX_FLOWS)
			return NULL;
	}

	fe = kzalloc(sizeof(*fe), GFP_ATOMIC);
	if (!fe)
		return NULL;
	fe->key = *key;
	fe->hash = hash;
	fe->cos = DPI_COS_AUDIT;
	fe->manual_cos = DPI_COS_AUDIT;
	fe->last_jiffies = jiffies;
	fe->pps_window_start = jiffies;
	hlist_add_head(&fe->hnode, &dpi_flow_ht[bkt]);
	dpi_flow_count++;
	return fe;
}

void dpi_ct_mark_update(struct nf_conn *ct, u32 set_bits, u32 clear_bits)
{
#ifdef CONFIG_NF_CONNTRACK_MARK
	u32 old, want;

	set_bits &= DPI_MARK_MASK;
	clear_bits &= DPI_MARK_MASK;
	old = READ_ONCE(ct->mark);
	do {
		want = (old & ~clear_bits) | set_bits;
		if (want == old)
			break;
	} while (!try_cmpxchg(&ct->mark, &old, want));
#endif
}

static bool dpi_extract_l4_payload(struct sk_buff *skb, u8 *proto_out,
				   u16 *sport_out, u16 *dport_out,
				   u8 *dst_buf, size_t *pay_len_out)
{
	unsigned int l4_off = 0, pay_off = 0;
	u8 proto = 0;
	__be16 frag_off = 0;

	*pay_len_out = 0;

	if (skb->protocol == htons(ETH_P_IP)) {
		struct iphdr _iph, *iph;

		iph = skb_header_pointer(skb, skb_network_offset(skb),
					 sizeof(_iph), &_iph);
		if (!iph || iph->ihl < 5)
			return false;
		if (iph->frag_off & htons(IP_OFFSET))
			return false;
		proto = iph->protocol;
		l4_off = skb_network_offset(skb) + iph->ihl * 4;
	} else if (skb->protocol == htons(ETH_P_IPV6)) {
		struct ipv6hdr _ip6h, *ip6h;
		int off;

		ip6h = skb_header_pointer(skb, skb_network_offset(skb),
					  sizeof(_ip6h), &_ip6h);
		if (!ip6h)
			return false;
		proto = ip6h->nexthdr;
		off = ipv6_skip_exthdr(skb, skb_network_offset(skb) + sizeof(*ip6h),
				       &proto, &frag_off);
		if (off < 0 || (frag_off & htons(0xfff8)))
			return false;
		l4_off = (unsigned int)off;
	} else {
		return false;
	}

	if (proto == IPPROTO_TCP) {
		struct tcphdr _th, *th;
		unsigned int hdr_len;

		th = skb_header_pointer(skb, l4_off, sizeof(_th), &_th);
		if (!th)
			return false;
		hdr_len = th->doff * 4;
		if (hdr_len < sizeof(*th))
			return false;
		*sport_out = ntohs(th->source);
		*dport_out = ntohs(th->dest);
		pay_off = l4_off + hdr_len;
	} else if (proto == IPPROTO_UDP) {
		struct udphdr _uh, *uh;

		uh = skb_header_pointer(skb, l4_off, sizeof(_uh), &_uh);
		if (!uh)
			return false;
		*sport_out = ntohs(uh->source);
		*dport_out = ntohs(uh->dest);
		pay_off = l4_off + sizeof(*uh);
	} else {
		return false;
	}

	*proto_out = proto;
	if (pay_off < skb->len) {
		size_t avail = min_t(size_t, skb->len - pay_off, DPI_PAYLOAD_CAP);
		const u8 *ptr = skb_header_pointer(skb, pay_off, avail, dst_buf);

		if (ptr) {
			if (ptr != dst_buf)
				memcpy(dst_buf, ptr, avail);
			*pay_len_out = avail;
		}
	}
	return true;
}

int dpi_set_wan_devs(const char *spec)
{
	struct dpi_wan_dev_list *next = NULL, *old;
	char *copy, *cur, *tok;

	copy = kstrdup(spec ? spec : "", GFP_KERNEL);
	if (!copy)
		return -ENOMEM;

	cur = copy;
	while ((tok = strsep(&cur, ", \t")) != NULL) {
		bool dup = false;
		u32 i;

		if (!*tok)
			continue;
		if (!dev_valid_name(tok)) {
			kfree(next);
			kfree(copy);
			return -EINVAL;
		}
		if (!next) {
			next = kzalloc(sizeof(*next), GFP_KERNEL);
			if (!next) {
				kfree(copy);
				return -ENOMEM;
			}
		}
		for (i = 0; i < next->count; i++) {
			if (strcmp(next->names[i], tok) == 0) {
				dup = true;
				break;
			}
		}
		if (dup)
			continue;
		if (next->count >= DPI_MAX_WAN_DEVS) {
			kfree(next);
			kfree(copy);
			return -EINVAL;
		}
		strscpy(next->names[next->count], tok, IFNAMSIZ);
		next->count++;
	}
	kfree(copy);

	mutex_lock(&dpi_wan_devs_lock);
	old = rcu_dereference_protected(dpi_wan_devs,
					lockdep_is_held(&dpi_wan_devs_lock));
	rcu_assign_pointer(dpi_wan_devs, next);
	mutex_unlock(&dpi_wan_devs_lock);
	if (old)
		kfree_rcu(old, rcu);
	return 0;
}

void dpi_format_wan_devs(char *buf, size_t buf_sz)
{
	const struct dpi_wan_dev_list *list;
	size_t off = 0;
	u32 i;

	if (!buf || buf_sz == 0)
		return;
	buf[0] = '\0';

	rcu_read_lock();
	list = rcu_dereference(dpi_wan_devs);
	if (list) {
		for (i = 0; i < list->count && off < buf_sz; i++)
			off += scnprintf(buf + off, buf_sz - off, "%s%s",
					 i ? "," : "", list->names[i]);
	}
	rcu_read_unlock();
}

static bool dpi_is_wan_ifname(const char *name)
{
	const struct dpi_wan_dev_list *list;
	u32 i;

	if (!name || !name[0])
		return false;

	rcu_read_lock();
	list = rcu_dereference(dpi_wan_devs);
	if (list) {
		for (i = 0; i < list->count; i++) {
			if (strcmp(name, list->names[i]) == 0) {
				rcu_read_unlock();
				return true;
			}
		}
	}
	rcu_read_unlock();

	return strncmp(name, "pon", 3) == 0 ||
	       strncmp(name, "pppoe", 5) == 0 ||
	       strncmp(name, "wan", 3) == 0 ||
	       strncmp(name, "mwan", 4) == 0;
}

/*
 * Determine whether a forwarded packet crosses LAN <-> WAN:
 *   1 = LAN -> WAN
 *   0 = WAN -> LAN
 *  -1 = LAN <-> LAN or indeterminate
 */
static int dpi_pkt_dir_is_lan_in(const struct nf_hook_state *state)
{
	bool in_br, out_br, in_wan, out_wan;

	if (!state || !state->in || !state->out)
		return -1;

	in_br = netif_is_bridge_master(state->in);
	out_br = netif_is_bridge_master(state->out);
	if (in_br != out_br)
		return in_br ? 1 : 0;

	in_wan = dpi_is_wan_ifname(state->in->name);
	out_wan = dpi_is_wan_ifname(state->out->name);
	if (in_wan == out_wan)
		return -1;
	return in_wan ? 0 : 1;
}

static bool dpi_extract_lan_mac(const struct sk_buff *skb,
				const struct net_device *indev,
				u8 mac_out[ETH_ALEN])
{
	const struct ethhdr *eh;

	if (!skb || !indev || !skb_mac_header_was_set(skb))
		return false;
	/* Only trust source MAC when packet entered from a LAN/bridge interface. */
	if (dpi_is_wan_ifname(indev->name) ||
	    (skb->dev && dpi_is_wan_ifname(skb->dev->name)))
		return false;
	eh = eth_hdr(skb);
	if (!eh || !is_valid_ether_addr(eh->h_source))
		return false;
	ether_addr_copy(mac_out, eh->h_source);
	return true;
}

/*
 * Resolve the LAN destination client's MAC address on WAN -> LAN forwarded
 * packets via the routed dst ARP/NDP neighbour cache (lock-free seqlock read).
 */
static bool dpi_extract_dst_lan_mac(struct sk_buff *skb,
				    const struct net_device *outdev,
				    u8 mac_out[ETH_ALEN])
{
	const struct dst_entry *dst;
	struct neighbour *n;
	bool ok = false;

	if (!skb || !outdev || dpi_is_wan_ifname(outdev->name) ||
	    outdev->addr_len != ETH_ALEN)
		return false;
	dst = skb_dst(skb);
	if (!dst || !dst->ops || !dst->ops->neigh_lookup)
		return false;
	n = dst_neigh_lookup_skb(dst, skb);
	if (!n)
		return false;
	if ((READ_ONCE(n->nud_state) & NUD_VALID) && n->dev &&
	    n->dev->addr_len == ETH_ALEN) {
		neigh_ha_snapshot(mac_out, n, n->dev);
		ok = is_valid_ether_addr(mac_out);
	}
	neigh_release(n);
	return ok;
}

static u64 dpi_ct_total_bytes(struct nf_conn *ct, u64 fallback)
{
	struct nf_conn_acct *acct = nf_conn_acct_find(ct);

	if (!acct)
		return fallback;
	return (u64)atomic64_read(&acct->counter[IP_CT_DIR_ORIGINAL].bytes) +
	       (u64)atomic64_read(&acct->counter[IP_CT_DIR_REPLY].bytes);
}

static u32 dpi_ct_total_pkts(struct nf_conn *ct, u32 fallback)
{
	struct nf_conn_acct *acct = nf_conn_acct_find(ct);

	if (!acct)
		return fallback;
	return (u32)(atomic64_read(&acct->counter[IP_CT_DIR_ORIGINAL].packets) +
		     atomic64_read(&acct->counter[IP_CT_DIR_REPLY].packets));
}

/*
 * Check whether a flow carries bulk-sized packets in at least one direction.
 * Checking per-direction averages prevents small reverse ACKs/SACKs (60-80B)
 * from diluting a 1400B/pkt unidirectional upload below the 512B threshold.
 */
static bool dpi_ct_is_bulk_shaped(struct nf_conn *ct, u64 fallback_bytes,
				  u32 fallback_pkts, u32 min_avg)
{
	struct nf_conn_acct *acct = nf_conn_acct_find(ct);

	if (acct) {
		u64 ob = (u64)atomic64_read(&acct->counter[IP_CT_DIR_ORIGINAL].bytes);
		u64 op = (u64)atomic64_read(&acct->counter[IP_CT_DIR_ORIGINAL].packets);
		u64 rb = (u64)atomic64_read(&acct->counter[IP_CT_DIR_REPLY].bytes);
		u64 rp = (u64)atomic64_read(&acct->counter[IP_CT_DIR_REPLY].packets);
		u64 tb = ob + rb;
		u64 tp = op + rp;

		if (op >= 4 && ob >= op * (u64)min_avg)
			return true;
		if (rp >= 4 && rb >= rp * (u64)min_avg)
			return true;
		return tp > 0 && tb >= tp * (u64)min_avg;
	}
	return fallback_pkts > 0 && fallback_bytes >= (u64)fallback_pkts * (u64)min_avg;
}

/*
 * Extract canonical (LAN_IP, local_UDP_port) + remote peer IP hash for
 * WAN-crossing UDP packets (works uniformly across SNAT, FullCone/UPnP DNAT,
 * and native IPv6 in both directions, while excluding LAN-to-LAN traffic).
 */
static bool dpi_extract_udp_wan_ep(const struct sk_buff *skb,
				   const struct nf_hook_state *state,
				   struct dpi_p2p_ep_key *ep_out,
				   u32 *peer_hash_out)
{
	bool in_br, out_br, lan_in;
	unsigned int l4_off;
	struct udphdr _uh, *uh;
	u16 sport, dport, local_port, remote_port;

	if (!skb || !state || !state->in || !state->out)
		return false;

	in_br = netif_is_bridge_master(state->in);
	out_br = netif_is_bridge_master(state->out);
	if (in_br != out_br) {
		lan_in = in_br;
	} else {
		bool in_wan = dpi_is_wan_ifname(state->in->name);
		bool out_wan = dpi_is_wan_ifname(state->out->name);

		if (in_wan == out_wan)
			return false;
		lan_in = !in_wan;
	}

	memset(ep_out, 0, sizeof(*ep_out));

	if (skb->protocol == htons(ETH_P_IP)) {
		struct iphdr _iph, *iph;
		__be32 lan_ip, remote_ip;

		iph = skb_header_pointer(skb, skb_network_offset(skb),
					 sizeof(_iph), &_iph);
		if (!iph || iph->ihl < 5 || iph->protocol != IPPROTO_UDP)
			return false;
		if (iph->frag_off & htons(IP_OFFSET))
			return false;
		l4_off = skb_network_offset(skb) + iph->ihl * 4;
		uh = skb_header_pointer(skb, l4_off, sizeof(_uh), &_uh);
		if (!uh)
			return false;
		sport = ntohs(uh->source);
		dport = ntohs(uh->dest);
		if (lan_in) {
			lan_ip = iph->saddr;
			remote_ip = iph->daddr;
			local_port = sport;
			remote_port = dport;
		} else {
			lan_ip = iph->daddr;
			remote_ip = iph->saddr;
			local_port = dport;
			remote_port = sport;
		}
		if (dpi_is_p2p_excluded_port(local_port, remote_port))
			return false;
		if (ipv4_is_multicast(remote_ip) || ipv4_is_loopback(remote_ip) ||
		    ipv4_is_zeronet(remote_ip) || ipv4_is_lbcast(remote_ip) ||
		    ipv4_is_linklocal_169(remote_ip))
			return false;
		ep_out->family = AF_INET;
		ep_out->local_port = htons(local_port);
		ep_out->lan_ip.v4 = lan_ip;
		*peer_hash_out = jhash_1word((__force u32)remote_ip, dpi_hash_seed);
		return true;
	}

	if (skb->protocol == htons(ETH_P_IPV6)) {
		struct ipv6hdr _ip6h, *ip6h;
		const struct in6_addr *lan_ip, *remote_ip;
		u8 nexthdr;
		__be16 frag_off = 0;
		int off, rtype;

		ip6h = skb_header_pointer(skb, skb_network_offset(skb),
					  sizeof(_ip6h), &_ip6h);
		if (!ip6h)
			return false;
		nexthdr = ip6h->nexthdr;
		off = ipv6_skip_exthdr(skb, skb_network_offset(skb) + sizeof(*ip6h),
				       &nexthdr, &frag_off);
		if (off < 0 || nexthdr != IPPROTO_UDP || (frag_off & htons(0xfff8)))
			return false;
		uh = skb_header_pointer(skb, (unsigned int)off, sizeof(_uh), &_uh);
		if (!uh)
			return false;
		sport = ntohs(uh->source);
		dport = ntohs(uh->dest);
		if (lan_in) {
			lan_ip = &ip6h->saddr;
			remote_ip = &ip6h->daddr;
			local_port = sport;
			remote_port = dport;
		} else {
			lan_ip = &ip6h->daddr;
			remote_ip = &ip6h->saddr;
			local_port = dport;
			remote_port = sport;
		}
		if (dpi_is_p2p_excluded_port(local_port, remote_port))
			return false;
		rtype = ipv6_addr_type(remote_ip);
		if (rtype & (IPV6_ADDR_ANY | IPV6_ADDR_LOOPBACK |
			     IPV6_ADDR_MULTICAST | IPV6_ADDR_LINKLOCAL))
			return false;
		ep_out->family = AF_INET6;
		ep_out->local_port = htons(local_port);
		ep_out->lan_ip.v6 = *lan_ip;
		*peer_hash_out = jhash(remote_ip, sizeof(*remote_ip), dpi_hash_seed);
		return true;
	}

	return false;
}

static bool dpi_p2p_ep_equal(const struct dpi_p2p_ep_key *a,
			     const struct dpi_p2p_ep_key *b)
{
	if (a->family != b->family || a->local_port != b->local_port)
		return false;
	if (a->family == AF_INET)
		return a->lan_ip.v4 == b->lan_ip.v4;
	return ipv6_addr_equal(&a->lan_ip.v6, &b->lan_ip.v6);
}

/*
 * Track multi-peer bulk UDP fan-out on a single LAN socket (must hold dpi_flow_lock).
 * Confirms an active P2P/PCDN swarm socket only once >= 8 distinct remote peer IPs
 * are contacted within 60s AND >= 3 of those peers exchange bulk datagrams (>= 900B).
 */
static bool dpi_p2p_swarm_observe_locked(const struct dpi_p2p_ep_key *ep,
					 u32 peer_hash, bool is_bulk)
{
	unsigned long now = jiffies;
	struct dpi_p2p_swarm_slot *slot = NULL, *free_slot = NULL, *lru_slot = NULL;
	u32 i;
	int pidx = -1;

	for (i = 0; i < DPI_P2P_SWARM_SLOTS; i++) {
		struct dpi_p2p_swarm_slot *s = &dpi_p2p_swarm_tab[i];

		if (s->used && dpi_p2p_ep_equal(&s->ep, ep)) {
			slot = s;
			break;
		}
		if (!s->used) {
			if (!free_slot)
				free_slot = s;
		} else if (!lru_slot || time_before(s->last_jiffies, lru_slot->last_jiffies)) {
			lru_slot = s;
		}
	}

	if (!slot) {
		slot = free_slot ? free_slot : lru_slot;
		memset(slot, 0, sizeof(*slot));
		slot->used = true;
		slot->ep = *ep;
		slot->window_start = now;
		slot->confirmed_until = now - 1;
	} else if (time_after(now, slot->window_start +
			      msecs_to_jiffies(DPI_P2P_SWARM_WINDOW_SEC * 1000U))) {
		slot->peer_count = 0;
		slot->bulk_count = 0;
		slot->window_start = now;
	}

	slot->last_jiffies = now;

	for (i = 0; i < slot->peer_count && i < DPI_P2P_SWARM_PEERS; i++) {
		if (slot->peer_hashes[i] == peer_hash) {
			pidx = (int)i;
			break;
		}
	}
	if (pidx < 0 && slot->peer_count < DPI_P2P_SWARM_PEERS)
		slot->peer_hashes[slot->peer_count++] = peer_hash;

	if (is_bulk) {
		bool seen_bulk = false;

		for (i = 0; i < slot->bulk_count && i < DPI_P2P_SWARM_BULK_PEERS; i++) {
			if (slot->bulk_hashes[i] == peer_hash) {
				seen_bulk = true;
				break;
			}
		}
		if (!seen_bulk && slot->bulk_count < DPI_P2P_SWARM_BULK_PEERS)
			slot->bulk_hashes[slot->bulk_count++] = peer_hash;
	}

	if (slot->peer_count >= DPI_P2P_SWARM_MIN_PEERS &&
	    slot->bulk_count >= DPI_P2P_SWARM_MIN_BULK) {
		slot->confirmed_until = now + msecs_to_jiffies(DPI_P2P_SWARM_HOLD_SEC * 1000U);
		return true;
	}

	if (time_before(now, slot->confirmed_until)) {
		if (is_bulk)
			slot->confirmed_until = now + msecs_to_jiffies(DPI_P2P_SWARM_HOLD_SEC * 1000U);
		return true;
	}

	return false;
}

static bool dpi_flow_wants_webrtc_ext(const struct dpi_tuple_key *key, u32 khash)
{
	struct dpi_flow_entry *fe;
	bool want = false;

	spin_lock_bh(&dpi_flow_lock);
	fe = dpi_flow_lookup_locked(key, khash);
	if (fe && fe->source == DPI_SRC_NONE && fe->app_slot == 0 && !fe->host[0] &&
	    (fe->p2p_flags & (DPI_P2P_STUN | DPI_P2P_DTLS_HS)) &&
	    !(fe->p2p_flags & DPI_P2P_SRTP))
		want = true;
	spin_unlock_bh(&dpi_flow_lock);
	return want;
}

static bool dpi_dns_should_emit(const struct dpi_tuple_key *key, const char *qname)
{
	u32 h;
	unsigned long now = jiffies;
	struct dpi_dns_dedup *slot;
	bool emit = true;

	h = jhash(qname, (u32)strlen(qname),
		  key->family == AF_INET ? (__force u32)key->ip.v4.src :
					   jhash(&key->ip.v6.src, 16, 0x53));
	spin_lock_bh(&dpi_audit_lock);
	slot = &dpi_dns_cache[h & (DPI_DNS_DEDUP_SLOTS - 1U)];
	if (slot->hash == h &&
	    time_before(now, slot->last_jiffies + msecs_to_jiffies(DPI_DNS_DEDUP_SEC * 1000U))) {
		emit = false;
	} else {
		slot->hash = h;
		slot->last_jiffies = now;
	}
	spin_unlock_bh(&dpi_audit_lock);
	return emit;
}

/* Optional lightweight LOCAL_IN hook for LAN -> router dnsmasq UDP/53 auditing. */
static unsigned int dpi_dns_local_in_hook(void *priv, struct sk_buff *skb,
					  const struct nf_hook_state *state)
{
	u8 proto = 0;
	u16 sport = 0, dport = 0;
	size_t pay_len = 0, qlen;
	u8 *scratch;
	char qname[DPI_HOST_LEN];
	struct dpi_tuple_key key;
	u8 mac[ETH_ALEN];
	bool has_mac;

	if (!READ_ONCE(dpi_cfg.audit_enabled) || !READ_ONCE(dpi_cfg.audit_dns))
		return NF_ACCEPT;
	/* Ignore WAN DNS probes and loopback router-local queries. */
	if (!skb || !state || !state->in || dpi_is_wan_ifname(state->in->name) ||
	    (skb->dev && dpi_is_wan_ifname(skb->dev->name)) ||
	    (state->in->flags & IFF_LOOPBACK))
		return NF_ACCEPT;

	local_bh_disable();
	scratch = this_cpu_ptr(dpi_scratch_buf);
	if (!dpi_extract_l4_payload(skb, &proto, &sport, &dport, scratch, &pay_len) ||
	    proto != IPPROTO_UDP || dport != 53 || pay_len < 17) {
		local_bh_enable();
		return NF_ACCEPT;
	}

	qlen = dpi_extract_dns_qname(scratch, pay_len, qname, sizeof(qname));
	local_bh_enable();
	if (qlen == 0)
		return NF_ACCEPT;

	memset(&key, 0, sizeof(key));
	key.proto = IPPROTO_UDP;
	key.sport = htons(sport);
	key.dport = htons(dport);
	if (skb->protocol == htons(ETH_P_IP)) {
		const struct iphdr *iph = ip_hdr(skb);

		key.family = AF_INET;
		key.ip.v4.src = iph->saddr;
		key.ip.v4.dst = iph->daddr;
	} else if (skb->protocol == htons(ETH_P_IPV6)) {
		const struct ipv6hdr *ip6h = ipv6_hdr(skb);

		key.family = AF_INET6;
		key.ip.v6.src = ip6h->saddr;
		key.ip.v6.dst = ip6h->daddr;
	} else {
		return NF_ACCEPT;
	}

	if (!dpi_dns_should_emit(&key, qname))
		return NF_ACCEPT;

	has_mac = dpi_extract_lan_mac(skb, state->in, mac);
	dpi_audit_emit(&key, mac, has_mac, 7, DPI_SRC_AUDIT_DNS, 0, 0, qname, skb->len);
	return NF_ACCEPT;
}

static unsigned int dpi_forward_hook(void *priv, struct sk_buff *skb,
				     const struct nf_hook_state *state)
{
	enum ip_conntrack_info ctinfo;
	struct nf_conn *ct;
	const struct nf_conntrack_tuple *ot, *rt;
	u32 mark = 0, khash, total_pkts, ct_pkts, eleph_bytes, pps_lim;
	u64 total_bytes, ct_bytes;
	u8 proto = 0;
	u16 sport = 0, dport = 0, max_pkts, eleph_max_pkts;
	size_t pay_len = 0;
	struct dpi_tuple_key key, alt_key;
	struct dpi_match_result res;
	struct dpi_udp_probe udp_probe;
	struct dpi_p2p_ep_key udp_ep;
	u32 udp_peer_hash = 0;
	bool has_nat = false;
	bool has_rt_key = false;
	bool orig_is_wan_in = false;
	int lan_in = -1;
	bool has_udp_probe = false;
	bool has_udp_ep = false;
	bool want_bt = false;
	bool matched_webrtc_p2p = false;
	bool matched_p2p_swarm = false;
	const struct dpi_ruleset *rs;
	u8 *scratch, *quic_buf;
	u8 pkt_mac[ETH_ALEN];
	bool pkt_has_mac = false;
	bool qos_enabled = READ_ONCE(dpi_cfg.enabled);
	bool audit_enabled = READ_ONCE(dpi_cfg.audit_enabled);
	bool is_exempt = false;
	bool finalize_done = false;
	bool emit_audit = false;
	u8 emit_mac[ETH_ALEN];
	bool emit_has_mac = false;
	char emit_host[DPI_HOST_LEN];
	u8 out_cos = 0;
	bool out_cos_valid = false;
	bool out_blocked = false;
	bool blocked_recheck = false;
	u8 out_src = DPI_SRC_NONE;
	u8 out_grp = 0;
	u16 out_app = 0;
	bool out_bt = false;
	u32 block_grp_mask = 0;
	u32 rs_gen = 0;
	bool has_blocks = false;
	bool is_manual_flow = false;
	u8 proto_fb_grp = 0;
	u16 proto_fb_app = 0;
	bool proto_fb_blk = false;
	bool matched_proto_fb = false;
	u32 rate_grp_mask = (u32)atomic_read(&dpi_rate_grp_mask);
	int host_lim_cnt = atomic_read(&dpi_host_lim_count);
	u8 flow_grp = 0;
	bool flow_is_limited = false;
	bool meter_has_mac = false;
	u8 meter_mac[ETH_ALEN];
	bool hw_host_has_mac = false;
	u8 hw_host_mac[ETH_ALEN];

	if (!qos_enabled && !audit_enabled && !READ_ONCE(dpi_blocked_mac_count) &&
	    !rate_grp_mask && host_lim_cnt <= 0)
		return NF_ACCEPT;

	ct = nf_ct_get(skb, &ctinfo);
	if (!ct || ctinfo == IP_CT_UNTRACKED)
		return NF_ACCEPT;

	ot = &ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;
	if (ot->dst.protonum != IPPROTO_TCP && ot->dst.protonum != IPPROTO_UDP)
		return NF_ACCEPT;

#ifdef CONFIG_NF_CONNTRACK_MARK
	mark = READ_ONCE(ct->mark);
#endif
	/*
	 * Persistent O(1) block check via ct->mark (survives dpi_flow_ht eviction
	 * and clear_flows). Tracked flows update per-app/per-group stats via fe;
	 * evicted flows stay dropped only while their stamped block epoch matches
	 * dpi_block_epoch so selective unblocking never blackholes evicted flows.
	 */
	if (unlikely(dpi_ct_is_blocked_mark(mark))) {
		bool rs_has_blocks;
		bool drop_pkt = false;
		u16 b_app = 0;
		u8 b_grp = 0;
		u8 mark_epoch = dpi_ct_blocked_epoch(mark);

		rcu_read_lock();
		rs = rcu_dereference(dpi_active_rs);
		rs_has_blocks = dpi_ruleset_has_blocks(rs) || (READ_ONCE(dpi_blocked_mac_count) > 0);
		rcu_read_unlock();

		if (rs_has_blocks &&
		    (ot->src.l3num == NFPROTO_IPV4 || ot->src.l3num == NFPROTO_IPV6)) {
			memset(&key, 0, sizeof(key));
			key.proto = ot->dst.protonum;
			key.sport = ot->src.u.all;
			key.dport = ot->dst.u.all;
			if (ot->src.l3num == NFPROTO_IPV4) {
				key.family = AF_INET;
				key.ip.v4.src = ot->src.u3.ip;
				key.ip.v4.dst = ot->dst.u3.ip;
			} else {
				key.family = AF_INET6;
				key.ip.v6.src = ot->src.u3.in6;
				key.ip.v6.dst = ot->dst.u3.in6;
			}
			khash = dpi_tuple_hash(&key);

			spin_lock_bh(&dpi_flow_lock);
			{
				struct dpi_flow_entry *bfe = dpi_flow_lookup_locked(&key, khash);
				u8 cur_epoch = READ_ONCE(dpi_block_epoch);

				if (bfe) {
					if (bfe->flags & DPI_FFLAG_ANY_BLOCKED) {
						bfe->pkts++;
						bfe->bytes += skb->len;
						bfe->last_jiffies = jiffies;
						b_app = bfe->app_slot;
						b_grp = bfe->audit_grp;
						if ((bfe->flags & DPI_FFLAG_MAC_BLOCKED) && bfe->has_mac) {
							struct dpi_blocked_mac_entry *bm =
								dpi_find_blocked_mac_locked(bfe->lan_mac);
							if (bm) {
								bm->blocked_pkts++;
								bm->blocked_bytes += skb->len;
							}
						}
						drop_pkt = true;
						if (mark_epoch != cur_epoch)
							dpi_ct_mark_update(ct,
									   DPI_MARK_BLOCKED_VAL(cur_epoch),
									   DPI_MARK_BLOCKED_MASK);
					} else {
						dpi_ct_mark_update(ct, 0, DPI_MARK_BLOCKED_MASK);
						mark &= ~DPI_MARK_BLOCKED_MASK;
					}
				} else if (mark_epoch == cur_epoch) {
					drop_pkt = true;
				} else {
					/* Block rule removed since eviction: clear stale mark & re-evaluate */
					dpi_ct_mark_update(ct, 0, DPI_MARK_BLOCKED_MASK);
					mark &= ~DPI_MARK_BLOCKED_MASK;
				}
			}
			spin_unlock_bh(&dpi_flow_lock);
		} else {
			dpi_ct_mark_update(ct, 0, DPI_MARK_BLOCKED_MASK);
			mark &= ~DPI_MARK_BLOCKED_MASK;
		}

		if (drop_pkt) {
			dpi_record_block(b_app, b_grp, skb->len, false);
			return NF_DROP;
		}
	}

	/* Fast per-device MAC silent-blackhole check (zero overhead when no MACs blocked) */
	if (unlikely(READ_ONCE(dpi_blocked_mac_count) > 0) &&
	    (ot->src.l3num == NFPROTO_IPV4 || ot->src.l3num == NFPROTO_IPV6)) {
		bool mac_drop = false;
		u8 m_mac[ETH_ALEN];
		int mac_lan_in = dpi_pkt_dir_is_lan_in(state);
		bool has_m_mac = (mac_lan_in != 0) &&
				 dpi_extract_lan_mac(skb, state->in, m_mac);

		if (!has_m_mac && mac_lan_in == 0)
			has_m_mac = dpi_extract_dst_lan_mac(skb, state->out, m_mac);

		if (dpi_tuple_from_ct(ot, &key)) {
			khash = dpi_tuple_hash(&key);
			spin_lock_bh(&dpi_flow_lock);
			{
				struct dpi_flow_entry *mfe = dpi_flow_lookup_locked(&key, khash);
				struct dpi_blocked_mac_entry *bm = NULL;

				if (has_m_mac)
					bm = dpi_find_blocked_mac_locked(m_mac);
				if (!bm && mfe && mfe->has_mac)
					bm = dpi_find_blocked_mac_locked(mfe->lan_mac);
				if (bm) {
					u8 cur_epoch = READ_ONCE(dpi_block_epoch);

					bm->blocked_pkts++;
					bm->blocked_bytes += skb->len;
					if (mfe) {
						mfe->flags |= DPI_FFLAG_MAC_BLOCKED;
						mfe->flags &= ~DPI_FFLAG_DONE;
						mfe->pkts++;
						mfe->bytes += skb->len;
						mfe->last_jiffies = jiffies;
					}
					dpi_ct_mark_update(ct,
							   DPI_MARK_BLOCKED_VAL(cur_epoch),
							   DPI_MARK_BLOCKED_MASK);
					mac_drop = true;
				}
			}
			spin_unlock_bh(&dpi_flow_lock);
		}
		if (mac_drop) {
			dpi_record_block(0, 0, skb->len, false);
			return NF_DROP;
		}
	}

	/* Fast path: manual override or already finalized flows -> zero DPI work */
	if (unlikely(mark & DPI_MARK_MANUAL)) {
		bool manual_has_blocks;
		u32 manual_rs_gen = 0;
		bool need_l7_inspect = false;
		int m_lan_in = -1;
		u8 m_mac[ETH_ALEN], m_grp = 0;
		bool m_host_lim = false;

		rcu_read_lock();
		rs = rcu_dereference(dpi_active_rs);
		if (rs) {
			manual_rs_gen = rs->gen;
			manual_has_blocks = dpi_ruleset_has_blocks(rs);
		} else {
			manual_has_blocks = false;
		}
		rcu_read_unlock();

		if (unlikely(rate_grp_mask || host_lim_cnt > 0)) {
			m_lan_in = dpi_pkt_dir_is_lan_in(state);
			if (m_lan_in >= 0 && host_lim_cnt > 0) {
				bool has_m = (m_lan_in == 1) ?
					dpi_extract_lan_mac(skb, state->in, m_mac) :
					dpi_extract_dst_lan_mac(skb, state->out, m_mac);

				if (has_m)
					m_host_lim = dpi_host_mac_is_limited(m_mac);
			}
		}

		if (unlikely(manual_has_blocks || !(mark & DPI_MARK_DONE) ||
			     rate_grp_mask || host_lim_cnt > 0) &&
		    (ot->src.l3num == NFPROTO_IPV4 || ot->src.l3num == NFPROTO_IPV6)) {
			bool already_blocked = false;
			u16 b_app = 0;
			u8 b_grp = 0;

			memset(&key, 0, sizeof(key));
			key.proto = ot->dst.protonum;
			key.sport = ot->src.u.all;
			key.dport = ot->dst.u.all;
			if (ot->src.l3num == NFPROTO_IPV4) {
				key.family = AF_INET;
				key.ip.v4.src = ot->src.u3.ip;
				key.ip.v4.dst = ot->dst.u3.ip;
			} else {
				key.family = AF_INET6;
				key.ip.v6.src = ot->src.u3.in6;
				key.ip.v6.dst = ot->dst.u3.in6;
			}
			khash = dpi_tuple_hash(&key);

			spin_lock_bh(&dpi_flow_lock);
			{
				struct dpi_flow_entry *bfe = dpi_flow_lookup_locked(&key, khash);
				bool gen_stale = (READ_ONCE(dpi_active_gen) != manual_rs_gen);
				bool m_limited;

				if (bfe) {
					m_grp = bfe->audit_grp;
					if (m_lan_in >= 0 && host_lim_cnt > 0 && !m_host_lim &&
					    bfe->has_mac && dpi_host_mac_is_limited(bfe->lan_mac)) {
						ether_addr_copy(m_mac, bfe->lan_mac);
						m_host_lim = true;
					}
				}
				m_limited = (m_lan_in >= 0) &&
					    (m_host_lim || dpi_grp_is_rate_limited(m_grp));

				if (bfe && (bfe->flags & DPI_FFLAG_ANY_BLOCKED)) {
					bfe->pkts++;
					bfe->bytes += skb->len;
					bfe->last_jiffies = jiffies;
					b_app = bfe->app_slot;
					b_grp = bfe->audit_grp;
					already_blocked = true;
					dpi_ct_mark_update(ct,
							   DPI_MARK_BLOCKED_VAL(READ_ONCE(dpi_block_epoch)),
							   DPI_MARK_BLOCKED_MASK);
				} else if ((manual_has_blocks || audit_enabled || gen_stale) &&
					   !(mark & DPI_MARK_DONE) &&
					   (!bfe || !(bfe->flags & DPI_FFLAG_L7_SEEN))) {
					/*
					 * Pre-handshake manual/classify/console flow while DPI
					 * block/audit rules are active (or ruleset just committed):
					 * complete L7 inspection before finalizing DPI_MARK_DONE.
					 */
					need_l7_inspect = true;
				} else if (manual_has_blocks &&
					   (!bfe || !(bfe->flags & DPI_FFLAG_L7_SEEN))) {
					need_l7_inspect = true;
				} else if (m_limited) {
					if (bfe) {
						bfe->flags &= ~DPI_FFLAG_DONE;
						bfe->pkts++;
						bfe->bytes += skb->len;
						bfe->last_jiffies = jiffies;
					}
					dpi_ct_mark_update(ct, 0, DPI_MARK_DONE);
				} else if (!(mark & DPI_MARK_DONE) && !gen_stale) {
					dpi_ct_mark_update(ct, DPI_MARK_DONE, 0);
				}
			}
			spin_unlock_bh(&dpi_flow_lock);

			if (already_blocked) {
				dpi_record_block(b_app, b_grp, skb->len, false);
				return NF_DROP;
			}
		} else if (!(mark & DPI_MARK_DONE)) {
			dpi_ct_mark_update(ct, DPI_MARK_DONE, 0);
		}

		if (!need_l7_inspect) {
			if (m_lan_in >= 0 && (m_host_lim || (m_grp > 0 && m_grp <= DPI_AUDIT_GRP_MAX))) {
				if (!dpi_meter_pkt(m_mac, m_host_lim, m_grp,
						   m_lan_in == 1, skb->len))
					return NF_DROP;
			}
			if (qos_enabled && (mark & DPI_MARK_COS_VALID))
				skb->priority = (mark & DPI_MARK_COS_MASK) >> DPI_MARK_COS_SHIFT;
			return NF_ACCEPT;
		}
		is_manual_flow = true;
	} else if (mark & DPI_MARK_DONE) {
		int done_lan_in = dpi_pkt_dir_is_lan_in(state);

		if (done_lan_in >= 0 && dpi_tuple_from_ct(ot, &key)) {
			u8 d_mac[ETH_ALEN], d_grp = DPI_AUDIT_GRP_OTHER;
			bool d_has_mac = false, d_host_lim = false, d_limited = false;
			bool accepted = true;

			if (host_lim_cnt > 0) {
				d_has_mac = (done_lan_in == 1) ?
					dpi_extract_lan_mac(skb, state->in, d_mac) :
					dpi_extract_dst_lan_mac(skb, state->out, d_mac);
				if (d_has_mac)
					d_host_lim = dpi_host_mac_is_limited(d_mac);
			}
			khash = dpi_tuple_hash(&key);
			spin_lock_bh(&dpi_flow_lock);
			{
				struct dpi_flow_entry *dfe = dpi_flow_lookup_locked(&key, khash);

				if (dfe) {
					if (dfe->audit_grp > 0 && dfe->audit_grp <= DPI_AUDIT_GRP_MAX)
						d_grp = dfe->audit_grp;
					if (!d_has_mac && dfe->has_mac) {
						ether_addr_copy(d_mac, dfe->lan_mac);
						d_has_mac = true;
					}
					if (host_lim_cnt > 0 && !d_host_lim &&
					    dfe->has_mac && dpi_host_mac_is_limited(dfe->lan_mac)) {
						ether_addr_copy(d_mac, dfe->lan_mac);
						d_host_lim = true;
					}
					d_limited = d_host_lim || dpi_grp_is_rate_limited(d_grp);
					if (d_limited) {
						dfe->flags &= ~DPI_FFLAG_DONE;
						dfe->pkts++;
						dfe->bytes += skb->len;
						dfe->last_jiffies = jiffies;
					}
				} else {
					d_limited = d_host_lim || dpi_grp_is_rate_limited(d_grp);
				}
			}
			spin_unlock_bh(&dpi_flow_lock);

			if (!d_has_mac) {
				d_has_mac = (done_lan_in == 1) ?
					dpi_extract_lan_mac(skb, state->in, d_mac) :
					dpi_extract_dst_lan_mac(skb, state->out, d_mac);
			}
			if (d_limited) {
				dpi_ct_mark_update(ct, 0, DPI_MARK_DONE);
				if (!dpi_meter_pkt(d_mac, d_host_lim, d_grp,
						   done_lan_in == 1, skb->len))
					accepted = false;
			} else if (d_grp > 0 && d_grp <= DPI_AUDIT_GRP_MAX) {
				if (!dpi_group_meter_pkt(d_grp, done_lan_in == 1, skb->len))
					accepted = false;
			}
			if (!accepted)
				return NF_DROP;
			if (d_has_mac)
				dpi_hw_host_record_cpu_pkt(d_mac, done_lan_in == 1, skb->len);
		}
		if (qos_enabled && (mark & DPI_MARK_COS_VALID))
			skb->priority = (mark & DPI_MARK_COS_MASK) >> DPI_MARK_COS_SHIFT;
		return NF_ACCEPT;
	}

	max_pkts = READ_ONCE(dpi_cfg.dpi_max_pkts);
	eleph_bytes = qos_enabled ? READ_ONCE(dpi_cfg.elephant_bytes) : 0;
	eleph_max_pkts = READ_ONCE(dpi_cfg.elephant_max_pkts);
	pps_lim = qos_enabled ? READ_ONCE(dpi_cfg.pps_guard_pps) : 0;
	ct_pkts = dpi_ct_total_pkts(ct, 0);
	ct_bytes = dpi_ct_total_bytes(ct, 0);

	/* Canonical 5-tuple from conntrack ORIGINAL & REPLY directions */
	if (!dpi_tuple_from_ct(ot, &key))
		return NF_ACCEPT;
	rt = &ct->tuplehash[IP_CT_DIR_REPLY].tuple;
	has_rt_key = dpi_tuple_from_ct(rt, &alt_key);
	if (has_rt_key && !dpi_tuple_is_reverse(&key, &alt_key))
		has_nat = true;
	lan_in = dpi_pkt_dir_is_lan_in(state);
	orig_is_wan_in = (lan_in >= 0) &&
		((CTINFO2DIR(ctinfo) == IP_CT_DIR_ORIGINAL) ? (lan_in == 0) : (lan_in == 1));

	memset(&res, 0, sizeof(res));
	memset(&udp_probe, 0, sizeof(udp_probe));
	khash = dpi_tuple_hash(&key);

	rcu_read_lock();
	rs = rcu_dereference(dpi_active_rs);
	rs_gen = rs ? rs->gen : 0;
	block_grp_mask = rs ? rs->block_grp_mask : 0;
	has_blocks = dpi_ruleset_has_blocks(rs);
	if (rs) {
		if (key.proto == IPPROTO_UDP) {
			proto_fb_grp = rs->proto_udp_grp;
			proto_fb_app = rs->proto_udp_app_slot;
			proto_fb_blk = rs->proto_udp_blocked ||
				       (proto_fb_grp > 0 && proto_fb_grp <= DPI_AUDIT_GRP_MAX &&
					!!(block_grp_mask & BIT(proto_fb_grp)));
		} else if (key.proto == IPPROTO_TCP) {
			proto_fb_grp = rs->proto_tcp_grp;
			proto_fb_app = rs->proto_tcp_app_slot;
			proto_fb_blk = rs->proto_tcp_blocked ||
				       (proto_fb_grp > 0 && proto_fb_grp <= DPI_AUDIT_GRP_MAX &&
					!!(block_grp_mask & BIT(proto_fb_grp)));
		}
	}
	is_exempt = (mark & DPI_MARK_EXEMPT) || dpi_is_exempt_rcu(rs, &key) ||
		    (has_nat && dpi_is_exempt_rcu(rs, &alt_key));
	want_bt = (qos_enabled && READ_ONCE(dpi_cfg.anti_bt)) ||
		  !!(block_grp_mask & BIT(DPI_AUDIT_GRP_BT));

	/*
	 * Fast-drop path for already-blocked flows (bypasses payload inspection and max_pkts cutoff)
	 * and fast meter-only path for already-classified rate-limited flows.
	 */
	if (unlikely(has_blocks || rate_grp_mask || host_lim_cnt > 0)) {
		bool already_blocked = false;
		bool re_done = false;
		bool fast_metered = false;
		bool bfe_host_lim = false;
		u8 bfe_grp = 0;
		u8 b_meter_mac[ETH_ALEN];
		u16 b_app = 0;
		u8 b_grp = 0;

		if (host_lim_cnt > 0 && lan_in >= 0 && !pkt_has_mac) {
			pkt_has_mac = (lan_in == 1) ?
				dpi_extract_lan_mac(skb, state->in, pkt_mac) :
				dpi_extract_dst_lan_mac(skb, state->out, pkt_mac);
		}
		if (pkt_has_mac && host_lim_cnt > 0 && lan_in >= 0 &&
		    dpi_host_mac_is_limited(pkt_mac)) {
			ether_addr_copy(b_meter_mac, pkt_mac);
			bfe_host_lim = true;
		}

		spin_lock_bh(&dpi_flow_lock);
		{
			struct dpi_flow_entry *bfe = dpi_flow_lookup_locked(&key, khash);
			bool bfe_limited;

			if (bfe) {
				bfe_grp = bfe->audit_grp;
				if (host_lim_cnt > 0 && lan_in >= 0 && !bfe_host_lim &&
				    bfe->has_mac && dpi_host_mac_is_limited(bfe->lan_mac)) {
					ether_addr_copy(b_meter_mac, bfe->lan_mac);
					bfe_host_lim = true;
				}
			}
			bfe_limited = (lan_in >= 0) &&
				      (bfe_host_lim || dpi_grp_is_rate_limited(bfe_grp));

			if (has_blocks && bfe && (bfe->flags & DPI_FFLAG_ANY_BLOCKED)) {
				u8 cur_epoch = READ_ONCE(dpi_block_epoch);

				bfe->pkts++;
				bfe->bytes += skb->len;
				bfe->last_jiffies = jiffies;
				b_app = bfe->app_slot;
				b_grp = bfe->audit_grp;
				already_blocked = true;
				if (!dpi_ct_is_blocked_mark(mark) ||
				    dpi_ct_blocked_epoch(mark) != cur_epoch)
					dpi_ct_mark_update(ct,
							   DPI_MARK_BLOCKED_VAL(cur_epoch),
							   DPI_MARK_BLOCKED_MASK);
			} else if (bfe && !(bfe->flags & DPI_FFLAG_ANY_BLOCKED) &&
				   bfe_limited && (bfe->flags & DPI_FFLAG_L7_SEEN) &&
				   (bfe->source != DPI_SRC_NONE || ct_pkts > max_pkts) &&
				   rs_gen == dpi_active_gen) {
				/*
				 * Already-classified flow held on CPU for rate limiting:
				 * skip L7 re-inspection and double-counting, meter directly.
				 */
				bfe->flags &= ~DPI_FFLAG_DONE;
				bfe->pkts++;
				bfe->bytes += skb->len;
				bfe->last_jiffies = jiffies;
				dpi_ct_mark_update(ct, 0, DPI_MARK_DONE);
				fast_metered = true;
			} else if (bfe && !(bfe->flags & DPI_FFLAG_ANY_BLOCKED) &&
				   !bfe_limited && (bfe->flags & DPI_FFLAG_DONE) &&
				   ct_pkts > max_pkts && rs_gen == dpi_active_gen) {
				/*
				 * Flow already passed current ruleset rebind and is finalized;
				 * re-stamp DPI_MARK_DONE immediately after a blocks/rate sweep
				 * so benign flows return to HW offload on the very next packet.
				 */
				bfe->pkts++;
				bfe->bytes += skb->len;
				bfe->last_jiffies = jiffies;
				dpi_ct_mark_update(ct, DPI_MARK_DONE, 0);
				re_done = true;
			}
		}
		spin_unlock_bh(&dpi_flow_lock);
		if (already_blocked) {
			rcu_read_unlock();
			dpi_record_block(b_app, b_grp, skb->len, false);
			return NF_DROP;
		}
		if (fast_metered) {
			rcu_read_unlock();
			if (!dpi_meter_pkt(b_meter_mac, bfe_host_lim, bfe_grp,
					   lan_in == 1, skb->len))
				return NF_DROP;
			if (qos_enabled && (mark & DPI_MARK_COS_VALID))
				skb->priority = (mark & DPI_MARK_COS_MASK) >> DPI_MARK_COS_SHIFT;
			return NF_ACCEPT;
		}
		if (re_done) {
			rcu_read_unlock();
			if (lan_in >= 0 && bfe_grp > 0 && bfe_grp <= DPI_AUDIT_GRP_MAX)
				dpi_group_meter_pkt(bfe_grp, lan_in == 1, skb->len);
			if (qos_enabled && (mark & DPI_MARK_COS_VALID))
				skb->priority = (mark & DPI_MARK_COS_MASK) >> DPI_MARK_COS_SHIFT;
			return NF_ACCEPT;
		}
	}

	if (eleph_bytes == 0 && (block_grp_mask & BIT(DPI_AUDIT_GRP_ELEPHANT)))
		eleph_bytes = 2U * 1024U * 1024U;

	/*
	 * Fast-path past the initial L7 handshake window:
	 *  - For UDP flows that saw STUN/DTLS handshake (and no SRTP), keep probing
	 *    up to DPI_P2P_EXT_MAX_PKTS so WebRTC DataChannel bulk AppData is caught.
	 *  - While waiting for elephant_bytes on raw/unidentified bulk flows, avoid
	 *    taking dpi_flow_lock on intermediate packets (sampling UDP swarm ticks).
	 */
	if (ct_pkts > max_pkts) {
		if (unlikely(has_blocks && rs && (rs->n_blocked_sigs || block_grp_mask)))
			dpi_inspect_port_bsig(rs, key.proto,
					      ntohs(key.sport), ntohs(key.dport),
					      &res);
		rcu_read_unlock();

		if (key.proto == IPPROTO_UDP && ct_pkts <= DPI_P2P_EXT_MAX_PKTS &&
		    want_bt && !is_exempt && !is_manual_flow && !res.blocked &&
		    dpi_flow_wants_webrtc_ext(&key, khash)) {
			atomic64_inc(&dpi_st.pkts_inspected);
			local_bh_disable();
			scratch = this_cpu_ptr(dpi_scratch_buf);
			if (dpi_extract_l4_payload(skb, &proto, &sport, &dport,
						   scratch, &pay_len) &&
			    proto == IPPROTO_UDP && pay_len > 0) {
				dpi_probe_webrtc_udp(sport, dport, scratch, pay_len, &udp_probe);
				has_udp_probe = true;
			}
			local_bh_enable();
		} else if (!res.blocked && !proto_fb_blk && proto_fb_grp == 0 &&
			   !rate_grp_mask && host_lim_cnt <= 0 &&
			   !is_manual_flow && !is_exempt && eleph_bytes > 0 &&
			   ct_pkts < eleph_max_pkts && ct_bytes < eleph_bytes &&
			   dpi_ct_is_bulk_shaped(ct, ct_bytes, ct_pkts, 512) &&
			   !(key.proto == IPPROTO_UDP && want_bt &&
			     (ct_pkts <= DPI_P2P_EXT_MAX_PKTS || (ct_pkts & 31U) == 0))) {
			return NF_ACCEPT;
		}
	} else {
		bool want_quic = READ_ONCE(dpi_cfg.audit_quic) || has_blocks;

		atomic64_inc(&dpi_st.pkts_inspected);
		local_bh_disable();
		scratch = this_cpu_ptr(dpi_scratch_buf);
		quic_buf = this_cpu_ptr(dpi_quic_buf);

		if (dpi_extract_l4_payload(skb, &proto, &sport, &dport, scratch, &pay_len)) {
			if (pay_len > 0 && audit_enabled && READ_ONCE(dpi_cfg.audit_dns) &&
			    proto == IPPROTO_UDP && dport == 53) {
				char qname[DPI_HOST_LEN];

				if (dpi_extract_dns_qname(scratch, pay_len, qname, sizeof(qname)) > 0 &&
				    dpi_dns_should_emit(&key, qname)) {
					const struct dpi_tuple_key *dns_emit_key =
						(orig_is_wan_in && has_rt_key) ? &alt_key : &key;

					pkt_has_mac = (lan_in != 0) &&
						dpi_extract_lan_mac(skb, state->in, pkt_mac);
					if (!pkt_has_mac && lan_in == 0)
						pkt_has_mac = dpi_extract_dst_lan_mac(skb, state->out, pkt_mac);
					dpi_audit_emit(dns_emit_key, pkt_mac, pkt_has_mac, 7,
						       DPI_SRC_AUDIT_DNS, 0, 0, qname, skb->len);
				}
			}
			dpi_inspect_payload(rs, proto, sport, dport, scratch, pay_len,
					    quic_buf, DPI_PAYLOAD_CAP,
					    want_bt, READ_ONCE(dpi_cfg.bt_cos),
					    want_quic, &res);
			if (proto == IPPROTO_UDP && pay_len > 0 && want_bt &&
			    !is_exempt && !is_manual_flow && !res.matched) {
				dpi_probe_webrtc_udp(sport, dport, scratch, pay_len, &udp_probe);
				has_udp_probe = true;
			}
		}
		local_bh_enable();
		rcu_read_unlock();
	}

	if (key.proto == IPPROTO_UDP && want_bt && !is_exempt && !is_manual_flow && !res.matched)
		has_udp_ep = dpi_extract_udp_wan_ep(skb, state, &udp_ep, &udp_peer_hash);

	if (!pkt_has_mac)
		pkt_has_mac = (lan_in != 0) &&
			dpi_extract_lan_mac(skb, state->in, pkt_mac);
	if (!pkt_has_mac && lan_in == 0)
		pkt_has_mac = dpi_extract_dst_lan_mac(skb, state->out, pkt_mac);
	emit_host[0] = '\0';

	/* Update flow cache + compute PPS + decide classification/audit/offload release */
	spin_lock_bh(&dpi_flow_lock);
	{
		struct dpi_flow_entry *fe = dpi_flow_upsert_locked(&key, khash);
		unsigned long now = jiffies;
		u32 cur_pps = 0;
		bool rs_stale = (rs_gen != dpi_active_gen);

		if (fe) {
			bool fe_manual = is_manual_flow || !!(fe->flags & DPI_FFLAG_MANUAL);

			/*
			 * Seed manual_cos from nftables classify/console_game or cockpit
			 * DPI_MARK_MANUAL so L7 DPI matches never clobber pinned CoS.
			 */
			if (is_manual_flow) {
				fe->flags |= DPI_FFLAG_MANUAL;
				if ((mark & DPI_MARK_COS_VALID) && fe->manual_cos > 7) {
					fe->manual_cos = (u8)((mark & DPI_MARK_COS_MASK) >>
							      DPI_MARK_COS_SHIFT);
					fe->flags |= DPI_FFLAG_COS_VALID;
				}
			}

			fe->pkts++;
			fe->bytes += skb->len;
			fe->last_jiffies = now;
			if (pkt_has_mac && !fe->has_mac) {
				ether_addr_copy(fe->lan_mac, pkt_mac);
				fe->has_mac = true;
			}
			if (is_exempt)
				fe->flags |= DPI_FFLAG_EXEMPT;
			if (skb->len >= DPI_P2P_BULK_PKT_LEN)
				fe->p2p_flags |= DPI_P2P_BULK_PKT;

			/* 1-second rolling PPS window */
			if (time_after(now, fe->pps_window_start + HZ)) {
				if (fe->pps_window_pkts > fe->peak_pps)
					fe->peak_pps = fe->pps_window_pkts;
				fe->pps_window_start = now;
				fe->pps_window_pkts = 1;
			} else {
				fe->pps_window_pkts++;
				if (fe->pps_window_pkts > fe->peak_pps)
					fe->peak_pps = fe->pps_window_pkts;
			}
			cur_pps = fe->peak_pps;

			if (res.host[0] && !fe->host[0])
				strscpy(fe->host, res.host, sizeof(fe->host));

			total_pkts = dpi_ct_total_pkts(ct, fe->pkts);
			total_bytes = dpi_ct_total_bytes(ct, fe->bytes);

			/* Update WebRTC DataChannel & UDP Multi-Peer Swarm P2P state */
			if (has_udp_probe) {
				if (udp_probe.is_stun)
					fe->p2p_flags |= DPI_P2P_STUN;
				if (udp_probe.is_dtls_hs)
					fe->p2p_flags |= DPI_P2P_DTLS_HS;
				if (udp_probe.is_srtp_cand &&
				    (fe->p2p_flags & (DPI_P2P_STUN | DPI_P2P_DTLS_HS)))
					fe->p2p_flags |= DPI_P2P_SRTP;
				if (udp_probe.is_dtls_app) {
					fe->p2p_flags |= DPI_P2P_DTLS_DATA;
					fe->dtls_bulk_pkts = (u8)min_t(u32, 255U,
								       fe->dtls_bulk_pkts +
								       udp_probe.dtls_app_bulk);
					fe->dtls_appdata_bytes = (u16)min_t(u32, 65535U,
									    fe->dtls_appdata_bytes +
									    udp_probe.dtls_app_bytes);
				} else if (udp_probe.is_dtls13_cand &&
					   (fe->p2p_flags & (DPI_P2P_STUN | DPI_P2P_DTLS_HS)) ==
					   (DPI_P2P_STUN | DPI_P2P_DTLS_HS) &&
					   !(fe->p2p_flags & DPI_P2P_SRTP)) {
					fe->p2p_flags |= DPI_P2P_DTLS_DATA;
					fe->dtls_appdata_bytes = (u16)min_t(u32, 65535U,
									    fe->dtls_appdata_bytes +
									    (pay_len > 16 ? pay_len - 16 : 0));
					if (pay_len >= 400U && fe->dtls_bulk_pkts < 255U)
						fe->dtls_bulk_pkts++;
				}
			}

			if (!res.matched && !rs_stale && !(fe->flags & DPI_FFLAG_BLOCKED) &&
			    !fe_manual && !is_exempt && want_bt &&
			    key.proto == IPPROTO_UDP && fe->source == DPI_SRC_NONE &&
			    fe->app_slot == 0 && !fe->host[0] &&
			    !(fe->p2p_flags & DPI_P2P_SRTP)) {
				bool swarm_hit = false;

				if (has_udp_ep) {
					bool peer_bulk = (skb->len >= DPI_P2P_BULK_PKT_LEN) ||
							 !!(fe->p2p_flags & DPI_P2P_BULK_PKT) ||
							 (total_bytes >= 65536ULL &&
							  dpi_ct_is_bulk_shaped(ct, total_bytes, total_pkts, 512));

					swarm_hit = dpi_p2p_swarm_observe_locked(&udp_ep,
										 udp_peer_hash,
										 peer_bulk);
				}

				if ((fe->p2p_flags & DPI_P2P_STUN) &&
				    (fe->p2p_flags & (DPI_P2P_DTLS_HS | DPI_P2P_DTLS_DATA)) &&
				    (fe->dtls_bulk_pkts >= 3U || fe->dtls_appdata_bytes >= 3072U)) {
					res.matched = true;
					res.is_bt = true;
					res.cos = READ_ONCE(dpi_cfg.bt_cos) & 0x7;
					res.source = DPI_SRC_BT_DPI;
					res.audit_grp = DPI_AUDIT_GRP_BT;
					matched_webrtc_p2p = true;
				} else if (swarm_hit && total_pkts >= 4U &&
					   (skb->len >= 400U || total_bytes >= 1024ULL)) {
					res.matched = true;
					res.is_bt = true;
					res.cos = READ_ONCE(dpi_cfg.bt_cos) & 0x7;
					res.source = DPI_SRC_BT_DPI;
					res.audit_grp = DPI_AUDIT_GRP_BT;
					matched_p2p_swarm = true;
				}
			}

			/*
			 * Re-check DPI_FFLAG_ANY_BLOCKED under dpi_flow_lock so a concurrent
			 * ruleset or MAC-block commit can never be overwritten by an in-flight worker.
			 */
			if (fe->flags & DPI_FFLAG_ANY_BLOCKED) {
				out_blocked = true;
				blocked_recheck = true;
				out_app = fe->app_slot;
				out_grp = fe->audit_grp;
				out_cos = DPI_COS_BLOCK;
				finalize_done = false;
				dpi_ct_mark_update(ct, 0, DPI_MARK_DONE);
			} else if (rs_stale) {
				/*
				 * A newer ruleset committed while this packet was being
				 * inspected under an older RCU snapshot; defer finalization
				 * so the next packet evaluates cleanly against the new ruleset.
				 */
				finalize_done = false;
			} else if (res.matched) {
				out_src = res.source;
				out_grp = res.audit_grp;
				out_app = res.app_slot;
				out_bt = res.is_bt;
				out_blocked = res.blocked ||
					(out_grp > 0 && out_grp <= DPI_AUDIT_GRP_MAX &&
					 !!(block_grp_mask & BIT(out_grp)));

				if (pay_len > 0 || res.host[0])
					fe->flags |= DPI_FFLAG_L7_SEEN;
				if (out_blocked) {
					out_cos = DPI_COS_BLOCK;
					out_cos_valid = false;
					finalize_done = false;
				} else if (fe_manual && fe->manual_cos <= 7) {
					out_cos = fe->manual_cos;
					out_cos_valid = qos_enabled;
					finalize_done = true;
				} else {
					out_cos = (res.cos <= 7) ? res.cos : DPI_COS_AUDIT;
					out_cos_valid = qos_enabled && (res.cos <= 7);
					finalize_done = true;

					if (out_cos_valid && !is_exempt && pps_lim > 0 &&
					    key.proto == IPPROTO_UDP && out_cos >= 6 &&
					    cur_pps > pps_lim) {
						out_cos = READ_ONCE(dpi_cfg.pps_guard_cos);
						out_src = DPI_SRC_PPS_GUARD;
						out_grp = DPI_AUDIT_GRP_PPS;
						atomic64_inc(&dpi_st.pps_guard_hits);
					}
				}

				fe->cos = out_cos;
				if (!fe_manual || out_blocked) {
					fe->source = out_src;
					fe->audit_grp = out_grp;
					fe->app_slot = out_app;
				} else {
					fe->app_slot = out_app;
					if (fe->audit_grp == 0 || fe->audit_grp == DPI_AUDIT_GRP_OTHER)
						fe->audit_grp = out_grp;
				}
				if (total_pkts > fe->pkts)
					fe->pkts = total_pkts;
				if (total_bytes > fe->bytes)
					fe->bytes = total_bytes;
				if (out_blocked) {
					fe->flags |= DPI_FFLAG_BLOCKED;
					fe->flags &= ~DPI_FFLAG_DONE;
				} else {
					fe->flags |= DPI_FFLAG_DONE;
				}
				if (out_cos_valid)
					fe->flags |= DPI_FFLAG_COS_VALID;
				if (out_bt)
					fe->flags |= DPI_FFLAG_BT;
			} else if (res.host[0] ||
				   (fe->host[0] && (fe->flags & DPI_FFLAG_L7_SEEN) &&
				    !(fe->flags & DPI_FFLAG_DONE) &&
				    fe->source == DPI_SRC_NONE)) {
				/*
				 * Unmatched normal website/CDN with valid TLS/QUIC/HTTP host:
				 * capture behavior audit event immediately and release to HW offload
				 * instead of holding normal web/streaming flows on CPU for 2 MB.
				 * If a wildcard protocol-wide cap/block (e.g. Global UDP Cap) is
				 * configured, defer packet 1 by one packet so mangle+5 nftables
				 * classify/exempt rules stamp ct->mark first, then bind on packet 2.
				 */
				bool host_fb_elig = (!fe_manual && !is_exempt &&
						     (proto_fb_blk || proto_fb_grp > 0) &&
						     !dpi_is_critical_proto_port(key.proto,
										 ntohs(key.sport),
										 ntohs(key.dport)));

				fe->flags |= DPI_FFLAG_L7_SEEN;
				if (host_fb_elig && total_pkts < 2U) {
					finalize_done = false;
				} else if (host_fb_elig && proto_fb_blk) {
					out_blocked = true;
					out_cos = DPI_COS_BLOCK;
					out_cos_valid = false;
					out_src = (res.host_source == DPI_SRC_QUIC_SNI ||
						   res.host_source == DPI_SRC_HTTP_HOST) ?
						  res.host_source :
						  (key.proto == IPPROTO_UDP ? DPI_SRC_QUIC_SNI : DPI_SRC_AUDIT_SNI);
					out_grp = proto_fb_grp;
					out_app = proto_fb_app;
					finalize_done = false;
					fe->cos = DPI_COS_BLOCK;
					fe->source = out_src;
					fe->audit_grp = out_grp;
					fe->app_slot = out_app;
					fe->flags |= DPI_FFLAG_BLOCKED;
					fe->flags &= ~DPI_FFLAG_DONE;
					matched_proto_fb = true;
				} else {
					out_src = (res.host_source == DPI_SRC_QUIC_SNI ||
						   res.host_source == DPI_SRC_HTTP_HOST) ?
						  res.host_source :
						  (key.proto == IPPROTO_UDP ? DPI_SRC_QUIC_SNI : DPI_SRC_AUDIT_SNI);
					out_cos = (fe_manual && fe->manual_cos <= 7) ? fe->manual_cos : DPI_COS_AUDIT;
					out_cos_valid = fe_manual && qos_enabled && (fe->manual_cos <= 7);
					out_grp = host_fb_elig ? proto_fb_grp : DPI_AUDIT_GRP_OTHER;
					out_app = host_fb_elig ? proto_fb_app : 0;
					finalize_done = true;
					fe->cos = out_cos;
					if (!fe_manual) {
						fe->source = out_src;
						fe->audit_grp = out_grp;
						fe->app_slot = out_app;
					}
					if (host_fb_elig)
						matched_proto_fb = true;
					fe->flags |= DPI_FFLAG_DONE;
				}
			} else if (!fe_manual && !is_exempt && eleph_bytes > 0 &&
				   fe->source == DPI_SRC_NONE && fe->app_slot == 0 && !fe->host[0] &&
				   total_bytes >= eleph_bytes) {
				fe->flags |= DPI_FFLAG_L7_SEEN;
				if (total_pkts > fe->pkts)
					fe->pkts = total_pkts;
				if (total_bytes > fe->bytes)
					fe->bytes = total_bytes;
				out_src = DPI_SRC_ELEPHANT;
				out_grp = DPI_AUDIT_GRP_ELEPHANT;
				out_blocked = !!(block_grp_mask & BIT(DPI_AUDIT_GRP_ELEPHANT));
				if (out_blocked) {
					out_cos = DPI_COS_BLOCK;
					out_cos_valid = false;
					finalize_done = false;
					fe->cos = DPI_COS_BLOCK;
					fe->source = out_src;
					fe->audit_grp = out_grp;
					fe->flags |= DPI_FFLAG_BLOCKED;
					fe->flags &= ~DPI_FFLAG_DONE;
				} else {
					out_cos = READ_ONCE(dpi_cfg.elephant_cos);
					out_cos_valid = true;
					finalize_done = true;
					fe->cos = out_cos;
					fe->source = out_src;
					fe->audit_grp = out_grp;
					fe->flags |= DPI_FFLAG_DONE | DPI_FFLAG_COS_VALID;
				}
				atomic64_inc(&dpi_st.elephant_hits);
			} else if (total_pkts >= max_pkts) {
				u16 warmup_pkts = max_t(u16, (u16)(max_pkts * 2U), 32U);
				bool hold_for_webrtc = (!fe_manual && !is_exempt && want_bt &&
							key.proto == IPPROTO_UDP &&
							fe->source == DPI_SRC_NONE &&
							fe->app_slot == 0 && !fe->host[0] &&
							total_pkts < DPI_P2P_EXT_MAX_PKTS &&
							(fe->p2p_flags & (DPI_P2P_STUN | DPI_P2P_DTLS_HS)) &&
							!(fe->p2p_flags & DPI_P2P_SRTP));
				bool bulk_ok = dpi_ct_is_bulk_shaped(ct, total_bytes, total_pkts, 512) ||
					       (total_pkts < warmup_pkts &&
						((fe->p2p_flags & DPI_P2P_BULK_PKT) ||
						 dpi_ct_is_bulk_shaped(ct, total_bytes, total_pkts, 256)));
				bool proto_fb_elig = (!fe_manual && !is_exempt && !hold_for_webrtc &&
						      fe->source == DPI_SRC_NONE &&
						      fe->app_slot == 0 && !fe->host[0] &&
						      !(fe->p2p_flags & DPI_P2P_SRTP) &&
						      (proto_fb_blk || proto_fb_grp > 0) &&
						      !dpi_is_critical_proto_port(key.proto,
										  ntohs(key.sport),
										  ntohs(key.dport)));
				bool hold_for_elephant = (!fe_manual && !is_exempt && !proto_fb_elig &&
							  eleph_bytes > 0 &&
							  fe->source == DPI_SRC_NONE &&
							  fe->app_slot == 0 && !fe->host[0] &&
							  total_pkts < eleph_max_pkts &&
							  bulk_ok);

				if (!hold_for_webrtc)
					fe->flags |= DPI_FFLAG_L7_SEEN;
				if (proto_fb_elig && proto_fb_blk) {
					if (total_pkts > fe->pkts)
						fe->pkts = total_pkts;
					if (total_bytes > fe->bytes)
						fe->bytes = total_bytes;
					out_blocked = true;
					out_cos = DPI_COS_BLOCK;
					out_cos_valid = false;
					out_src = DPI_SRC_PORT_SIG;
					out_grp = proto_fb_grp;
					out_app = proto_fb_app;
					fe->cos = DPI_COS_BLOCK;
					fe->source = out_src;
					fe->audit_grp = out_grp;
					fe->app_slot = out_app;
					fe->flags |= DPI_FFLAG_BLOCKED;
					fe->flags &= ~DPI_FFLAG_DONE;
					finalize_done = false;
					matched_proto_fb = true;
				} else if (!hold_for_webrtc && !hold_for_elephant &&
					   !(fe->flags & DPI_FFLAG_BLOCKED)) {
					if (total_pkts > fe->pkts)
						fe->pkts = total_pkts;
					if (total_bytes > fe->bytes)
						fe->bytes = total_bytes;
					finalize_done = true;
					fe->flags |= DPI_FFLAG_DONE;
					if (proto_fb_elig) {
						out_src = DPI_SRC_PORT_SIG;
						out_grp = proto_fb_grp;
						out_app = proto_fb_app;
						fe->source = out_src;
						fe->audit_grp = out_grp;
						fe->app_slot = out_app;
						matched_proto_fb = true;
					} else if (fe->audit_grp == 0) {
						out_grp = DPI_AUDIT_GRP_OTHER;
						fe->audit_grp = DPI_AUDIT_GRP_OTHER;
					}
					if (fe_manual && fe->manual_cos <= 7) {
						out_cos = fe->manual_cos;
						fe->cos = out_cos;
						out_cos_valid = qos_enabled;
					} else if (qos_enabled && !is_exempt &&
						   key.proto == IPPROTO_UDP &&
						   (fe->p2p_flags & DPI_P2P_BULK_PKT)) {
						/*
						 * Pin default_cos on unclassified bulk UDP flows
						 * so a stray small ACK packet on the offload edge
						 * cannot trigger nft __small_pkt (VoQ 5/6).
						 */
						out_cos = READ_ONCE(dpi_cfg.default_cos) & 0x7;
						fe->cos = out_cos;
						fe->flags |= DPI_FFLAG_COS_VALID;
						out_cos_valid = true;
					} else if (proto_fb_elig) {
						out_cos = DPI_COS_AUDIT;
						fe->cos = out_cos;
					}
				}
			}

			if (audit_enabled && !fe->audit_logged &&
			    (finalize_done || out_blocked) &&
			    (res.matched || matched_proto_fb || fe->host[0] || out_blocked ||
			     out_src == DPI_SRC_ELEPHANT || out_src == DPI_SRC_PPS_GUARD)) {
				fe->audit_logged = true;
				emit_audit = true;
				emit_has_mac = fe->has_mac;
				if (fe->has_mac)
					ether_addr_copy(emit_mac, fe->lan_mac);
				strscpy(emit_host, fe->host, sizeof(emit_host));
			}
		} else {
			total_pkts = dpi_ct_total_pkts(ct, 0);
			total_bytes = dpi_ct_total_bytes(ct, skb->len);
			if (rs_stale) {
				finalize_done = false;
			} else if (res.matched) {
				out_src = res.source;
				out_grp = res.audit_grp;
				out_app = res.app_slot;
				out_bt = res.is_bt;
				out_blocked = res.blocked ||
					(out_grp > 0 && out_grp <= DPI_AUDIT_GRP_MAX &&
					 !!(block_grp_mask & BIT(out_grp)));
				if (out_blocked) {
					out_cos = DPI_COS_BLOCK;
					out_cos_valid = false;
					finalize_done = false;
				} else if (is_manual_flow && (mark & DPI_MARK_COS_VALID)) {
					out_cos = (u8)((mark & DPI_MARK_COS_MASK) >>
						       DPI_MARK_COS_SHIFT);
					out_cos_valid = qos_enabled;
					finalize_done = true;
				} else {
					out_cos = (res.cos <= 7) ? res.cos : DPI_COS_AUDIT;
					out_cos_valid = qos_enabled && (res.cos <= 7);
					finalize_done = true;
				}
			} else if (res.host[0]) {
				if (proto_fb_blk && !is_manual_flow && !is_exempt &&
				    !dpi_is_critical_proto_port(key.proto,
								ntohs(key.sport),
								ntohs(key.dport))) {
					out_blocked = true;
					out_cos = DPI_COS_BLOCK;
					out_src = (res.host_source == DPI_SRC_QUIC_SNI ||
						   res.host_source == DPI_SRC_HTTP_HOST) ?
						  res.host_source : DPI_SRC_AUDIT_SNI;
					out_grp = proto_fb_grp;
					out_app = proto_fb_app;
					finalize_done = false;
					matched_proto_fb = true;
				} else {
					finalize_done = true;
					if (out_grp == 0)
						out_grp = DPI_AUDIT_GRP_OTHER;
				}
			} else if (!is_manual_flow && !is_exempt && eleph_bytes > 0 &&
				   total_bytes >= eleph_bytes) {
				out_src = DPI_SRC_ELEPHANT;
				out_grp = DPI_AUDIT_GRP_ELEPHANT;
				out_blocked = !!(block_grp_mask & BIT(DPI_AUDIT_GRP_ELEPHANT));
				if (out_blocked) {
					out_cos = DPI_COS_BLOCK;
					out_cos_valid = false;
					finalize_done = false;
				} else {
					out_cos = READ_ONCE(dpi_cfg.elephant_cos);
					out_cos_valid = true;
					finalize_done = true;
				}
				atomic64_inc(&dpi_st.elephant_hits);
			} else if (total_pkts >= max_pkts) {
				if (proto_fb_blk && !is_manual_flow && !is_exempt &&
				    !dpi_is_critical_proto_port(key.proto,
								ntohs(key.sport),
								ntohs(key.dport))) {
					out_blocked = true;
					out_cos = DPI_COS_BLOCK;
					out_src = DPI_SRC_PORT_SIG;
					out_grp = proto_fb_grp;
					out_app = proto_fb_app;
					finalize_done = false;
					matched_proto_fb = true;
				} else {
					finalize_done = true;
					if (out_grp == 0)
						out_grp = DPI_AUDIT_GRP_OTHER;
				}
			}
		}

		/*
		 * Suppress DPI_MARK_DONE whenever this flow matches an active
		 * per-group rate limit or per-host MAC limit so PPE2 offload
		 * never bypasses the kernel token-bucket limiters.
		 */
		if (!out_blocked) {
			flow_grp = fe ? fe->audit_grp : out_grp;
			if (lan_in >= 0) {
				if (fe && fe->has_mac) {
					ether_addr_copy(hw_host_mac, fe->lan_mac);
					hw_host_has_mac = true;
				} else if (pkt_has_mac) {
					ether_addr_copy(hw_host_mac, pkt_mac);
					hw_host_has_mac = true;
				}
			}
			if (unlikely(rate_grp_mask || host_lim_cnt > 0) && lan_in >= 0) {
				bool grp_lim = dpi_grp_is_rate_limited(flow_grp);
				bool host_lim = false;

				if (host_lim_cnt > 0) {
					if (pkt_has_mac && dpi_host_mac_is_limited(pkt_mac)) {
						ether_addr_copy(meter_mac, pkt_mac);
						meter_has_mac = true;
						host_lim = true;
					} else if (fe && fe->has_mac &&
						   dpi_host_mac_is_limited(fe->lan_mac)) {
						ether_addr_copy(meter_mac, fe->lan_mac);
						meter_has_mac = true;
						host_lim = true;
					}
				}
				if (grp_lim || host_lim) {
					finalize_done = false;
					flow_is_limited = true;
					if (fe)
						fe->flags &= ~DPI_FFLAG_DONE;
				}
			}
		}

		/*
		 * Perform ct->mark updates while still holding dpi_flow_lock so
		 * dpi_rebind_flows_ruleset() and dpi_forward_hook() are strictly
		 * serialized on DPI_MARK_DONE transitions (lock-free cmpxchg).
		 */
		if (out_blocked) {
			dpi_ct_mark_update(ct, DPI_MARK_BLOCKED_VAL(READ_ONCE(dpi_block_epoch)),
					   DPI_MARK_BLOCKED_MASK);
		} else if (finalize_done || out_cos_valid || is_exempt || flow_is_limited) {
			u32 set_bits = 0, clear_bits = 0;

			if (finalize_done)
				set_bits |= DPI_MARK_DONE;
			else if (flow_is_limited)
				clear_bits |= DPI_MARK_DONE;
			if (qos_enabled && out_bt)
				set_bits |= DPI_MARK_BT;
			if (qos_enabled && is_exempt)
				set_bits |= DPI_MARK_EXEMPT;
			if (out_cos_valid) {
				set_bits |= DPI_MARK_COS_VALID |
					    ((u32)(out_cos & 0x7) << DPI_MARK_COS_SHIFT);
				clear_bits |= DPI_MARK_COS_MASK;
				skb->priority = out_cos & 0x7;
			}
			if (set_bits || clear_bits)
				dpi_ct_mark_update(ct, set_bits, clear_bits);
		}
	}
	spin_unlock_bh(&dpi_flow_lock);

	if (res.matched) {
		atomic64_inc(&dpi_st.flows_classified);
		switch (res.source) {
		case DPI_SRC_TLS_SNI:	atomic64_inc(&dpi_st.sni_hits); break;
		case DPI_SRC_QUIC_SNI:	atomic64_inc(&dpi_st.quic_hits); break;
		case DPI_SRC_HTTP_HOST:	atomic64_inc(&dpi_st.http_hits); break;
		case DPI_SRC_OAF_BYTES:	atomic64_inc(&dpi_st.oaf_hits); break;
		case DPI_SRC_BT_DPI:
			atomic64_inc(&dpi_st.bt_hits);
			if (matched_webrtc_p2p)
				atomic64_inc(&dpi_st.webrtc_p2p_hits);
			if (matched_p2p_swarm)
				atomic64_inc(&dpi_st.p2p_swarm_hits);
			break;
		case DPI_SRC_PORT_SIG:	atomic64_inc(&dpi_st.port_hits); break;
		default: break;
		}
		if (out_app)
			dpi_record_app_hit(out_app, total_bytes);
	} else {
		if (matched_proto_fb) {
			atomic64_inc(&dpi_st.flows_classified);
			atomic64_inc(&dpi_st.port_hits);
			if (out_app)
				dpi_record_app_hit(out_app, total_bytes);
		}
		if (res.host_source == DPI_SRC_QUIC_SNI)
			atomic64_inc(&dpi_st.quic_hits);
		else if (res.host[0] &&
			 (res.host_source == DPI_SRC_TLS_SNI ||
			  res.host_source == DPI_SRC_AUDIT_SNI))
			atomic64_inc(&dpi_st.sni_hits);
		else if (res.host[0] && res.host_source == DPI_SRC_HTTP_HOST)
			atomic64_inc(&dpi_st.http_hits);
	}

	if (emit_audit) {
		/*
		 * For WAN->LAN inbound flows (FullCone NAT, UPnP, DNAT, inbound IPv6),
		 * conntrack ORIGINAL has src=remote_WAN_peer, dst=WAN/LAN; REPLY has
		 * src=real_LAN_client, dst=remote_WAN_peer. Always orient audit events
		 * as (LAN client -> remote peer) so per-device profiles stay clean.
		 */
		const struct dpi_tuple_key *emit_key =
			(orig_is_wan_in && has_rt_key) ? &alt_key : &key;

		dpi_audit_emit(emit_key, emit_mac, emit_has_mac, out_cos, out_src,
			       out_grp, out_app, emit_host, total_bytes);
	}

	if (out_blocked) {
		dpi_record_block(out_app, out_grp, skb->len, !blocked_recheck);
		return NF_DROP;
	}

	if (lan_in >= 0 && (meter_has_mac || (flow_grp > 0 && flow_grp <= DPI_AUDIT_GRP_MAX))) {
		if (!dpi_meter_pkt(meter_mac, meter_has_mac, flow_grp,
				   lan_in == 1, skb->len))
			return NF_DROP;
	}
	if (lan_in >= 0 && hw_host_has_mac)
		dpi_hw_host_record_cpu_pkt(hw_host_mac, lan_in == 1, skb->len);

	return NF_ACCEPT;
}

static const struct nf_hook_ops dpi_nf_hooks[] = {
	{
		.hook = dpi_forward_hook,
		.pf = NFPROTO_INET,
		.hooknum = NF_INET_FORWARD,
		.priority = NF_IP_PRI_MANGLE + 4,
	},
	{
		.hook = dpi_dns_local_in_hook,
		.pf = NFPROTO_INET,
		.hooknum = NF_INET_LOCAL_IN,
		.priority = NF_IP_PRI_MANGLE + 4,
	},
};

static void dpi_gc_fn(struct work_struct *work)
{
	unsigned long cutoff = jiffies - msecs_to_jiffies(DPI_FLOW_IDLE_SEC * 1000);
	unsigned long blocked_cutoff = jiffies - msecs_to_jiffies(DPI_BLOCKED_MAX_IDLE_SEC * 1000UL);
	u32 bkt;

	spin_lock_bh(&dpi_flow_lock);
	for (bkt = 0; bkt < DPI_FLOW_HASH_BUCKETS; bkt++) {
		struct dpi_flow_entry *fe;
		struct hlist_node *tmp;

		hlist_for_each_entry_safe(fe, tmp, &dpi_flow_ht[bkt], hnode) {
			if (!time_before(fe->last_jiffies, cutoff))
				continue;
			/*
			 * Never GC a blocked flow at 180s while its nf_conn is still alive
			 * (TCP ESTABLISHED timeout >> 180s), otherwise resuming traffic would
			 * skip L7 inspection and permanently unblock the connection.
			 */
			if ((fe->flags & DPI_FFLAG_ANY_BLOCKED) &&
			    !time_before(fe->last_jiffies, blocked_cutoff) &&
			    dpi_ct_exists_by_key(&fe->key))
				continue;
			/*
			 * Keep actively HW-offloaded flows in dpi_flow_ht so long-lived
			 * streams retain their audit group mapping if re-offloaded.
			 */
			if (!(fe->flags & DPI_FFLAG_ANY_BLOCKED) &&
			    dpi_ct_is_offloaded_by_key(&fe->key)) {
				fe->last_jiffies = jiffies;
				continue;
			}
			if (!(fe->flags & DPI_FFLAG_ANY_BLOCKED))
				dpi_update_ct_mark_by_key(&fe->key, 0, DPI_MARK_DONE);
			dpi_flow_remove_locked(fe);
		}
	}
	spin_unlock_bh(&dpi_flow_lock);

	schedule_delayed_work(&dpi_gc_work, msecs_to_jiffies(DPI_GC_INTERVAL_SEC * 1000));
}

#ifdef AIROHA_SOC_BUS_HAS_ACNT
static bool dpi_mac_is_blocked_check(const u8 *mac)
{
	bool blocked;

	if (!mac || READ_ONCE(dpi_blocked_mac_count) == 0)
		return false;

	spin_lock_bh(&dpi_flow_lock);
	blocked = (dpi_find_blocked_mac_locked(mac) != NULL);
	spin_unlock_bh(&dpi_flow_lock);
	return blocked;
}

static bool dpi_host_has_rate_limit(const u8 *mac, bool is_ul)
{
	const struct dpi_host_limit_entry *h;
	bool limited = false;

	if (!mac || !atomic_read(&dpi_host_lim_count))
		return false;

	spin_lock_bh(&dpi_host_lim_lock);
	h = dpi_host_lim_find_locked(mac);
	if (h)
		limited = is_ul ? (h->up_kbps > 0) : (h->down_kbps > 0);
	spin_unlock_bh(&dpi_host_lim_lock);
	return limited;
}

static bool dpi_grp_has_dir_rate_limit(u8 grp, bool is_ul)
{
	struct dpi_group_entry *e;
	bool limited;

	if (!dpi_grp_is_rate_limited(grp))
		return false;

	e = &dpi_groups[grp];
	spin_lock_bh(&e->lock);
	limited = is_ul ? (e->ul_kbps > 0) : (e->dl_kbps > 0);
	spin_unlock_bh(&e->lock);
	return limited;
}

static void dpi_acnt_resolve_flow(const struct airoha_acnt_flow_query *q,
				  struct airoha_acnt_target *out)
{
	struct net_device *idev, *odev;
	bool in_wan, out_wan, is_ul;
	struct nf_conntrack_tuple tuple;
	struct nf_conntrack_tuple_hash *h;
	u8 grp = DPI_AUDIT_GRP_OTHER;
	u8 mac[ETH_ALEN];
	u8 mwan_id = 0;
	u8 qos_qid = 0;
	bool has_mac = false;
	bool has_qid = false;
	bool flow_blocked = false;

	if (!out)
		return;

	out->acnt_g0 = AIROHA_ACNT_G0_DISABLED;
	out->acnt_g1 = AIROHA_ACNT_G1_DISABLED;
	out->acnt_g2 = AIROHA_ACNT_G2_DISABLED;
	out->flags = 0;
	out->resolved_grp = 0;
	out->resolved_is_ul = 0;
	out->resolved_has_mac = 0;
	memset(out->resolved_mac, 0, ETH_ALEN);

	if (!q || (q->family != AF_INET && q->family != AF_INET6))
		return;

	idev = dev_get_by_index_rcu(&init_net, q->ingress_ifindex);
	odev = dev_get_by_index_rcu(&init_net, q->egress_ifindex);
	in_wan = idev && dpi_is_wan_ifname(idev->name);
	out_wan = odev && dpi_is_wan_ifname(odev->name);

	memset(&tuple, 0, sizeof(tuple));
	tuple.dst.protonum = q->proto;
	tuple.src.u.all = q->sport;
	tuple.dst.u.all = q->dport;
	tuple.dst.dir = IP_CT_DIR_ORIGINAL;
	if (q->family == AF_INET) {
		tuple.src.l3num = NFPROTO_IPV4;
		tuple.src.u3.ip = q->v4.saddr;
		tuple.dst.u3.ip = q->v4.daddr;
	} else {
		tuple.src.l3num = NFPROTO_IPV6;
		tuple.src.u3.in6 = q->v6.saddr;
		tuple.dst.u3.in6 = q->v6.daddr;
	}

	/*
	 * Even if an Ethernet WAN (e.g. lan2) is not yet listed in wan_devs,
	 * Multi-WAN marks routed connections in ct->mark [23:16] (1..15).
	 * Bind ACNT_G1 (UL slots 0..14, DL slots 15..29) without disturbing
	 * G0/G2 QoS accounting on pure LAN-to-LAN flows (mwan_id == 0).
	 */
	if (in_wan == out_wan) {
#ifdef CONFIG_NF_CONNTRACK_MARK
		if (!in_wan && q->egress_type == AIROHA_ACNT_EGRESS_QDMA &&
		    READ_ONCE(dpi_acnt_g1_slots) >= 30U) {
			h = nf_conntrack_find_get(&init_net, &nf_ct_zone_dflt,
						  &tuple);
			if (h) {
				struct nf_conn *ct = nf_ct_tuplehash_to_ctrack(h);
				u32 ctm = READ_ONCE(ct->mark);

				mwan_id = (u8)((ctm >> 16) & 0xffU);
				if (mwan_id >= 1U && mwan_id <= 15U) {
					bool g1_ul = (NF_CT_DIRECTION(h) ==
						      IP_CT_DIR_ORIGINAL);

					out->acnt_g1 = g1_ul ?
						(u8)(mwan_id - 1U) :
						(u8)(15U + mwan_id - 1U);
				}
				if (ctm & DPI_MARK_COS_VALID) {
					qos_qid = (u8)((ctm & DPI_MARK_COS_MASK) >>
						       DPI_MARK_COS_SHIFT);
					out->flags |= AIROHA_ACNT_TGT_HAS_QID |
						      ((qos_qid & 0x7U) <<
						       AIROHA_ACNT_TGT_QID_SHIFT);
				} else if (mwan_id >= 1U && READ_ONCE(dpi_cfg.enabled)) {
					qos_qid = READ_ONCE(dpi_cfg.default_cos) & 0x7U;
					out->flags |= AIROHA_ACNT_TGT_HAS_QID |
						      ((qos_qid & 0x7U) <<
						       AIROHA_ACNT_TGT_QID_SHIFT);
				}
				nf_ct_put(ct);
			}
		}
#endif
		return;
	}
	is_ul = out_wan;

	h = nf_conntrack_find_get(&init_net, &nf_ct_zone_dflt, &tuple);
	if (h) {
		struct nf_conn *ct = nf_ct_tuplehash_to_ctrack(h);
		const struct nf_conntrack_tuple *ot =
			&ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;
		struct dpi_tuple_key okey;

#ifdef CONFIG_NF_CONNTRACK_MARK
		{
			u32 ctm = READ_ONCE(ct->mark);

			mwan_id = (u8)((ctm >> 16) & 0xffU);
			if (ctm & DPI_MARK_COS_VALID) {
				qos_qid = (u8)((ctm & DPI_MARK_COS_MASK) >>
					       DPI_MARK_COS_SHIFT);
				has_qid = true;
			}
		}
#endif
		if (dpi_tuple_from_ct(ot, &okey)) {
			u32 khash = dpi_tuple_hash(&okey);
			struct dpi_flow_entry *fe;

			spin_lock_bh(&dpi_flow_lock);
			fe = dpi_flow_lookup_locked(&okey, khash);
			if (fe) {
				grp = (fe->audit_grp >= 1 &&
				       fe->audit_grp <= DPI_AUDIT_GRP_MAX) ?
				      fe->audit_grp : DPI_AUDIT_GRP_OTHER;
				flow_blocked = !!(fe->flags & DPI_FFLAG_ANY_BLOCKED);
				if (!has_qid && (fe->flags & DPI_FFLAG_COS_VALID) &&
				    fe->cos <= 7U) {
					qos_qid = fe->cos;
					has_qid = true;
				}
				if (fe->has_mac) {
					ether_addr_copy(mac, fe->lan_mac);
					has_mac = true;
				}
			}
			spin_unlock_bh(&dpi_flow_lock);
		}
		nf_ct_put(ct);
	}
	if (!has_qid && READ_ONCE(dpi_cfg.enabled)) {
		qos_qid = READ_ONCE(dpi_cfg.default_cos) & 0x7U;
		has_qid = true;
	}
	if (has_qid)
		out->flags |= AIROHA_ACNT_TGT_HAS_QID |
			      ((qos_qid & 0x7U) << AIROHA_ACNT_TGT_QID_SHIFT);

	if (!is_ul && !has_mac && is_valid_ether_addr(q->dst_mac)) {
		ether_addr_copy(mac, q->dst_mac);
		has_mac = true;
	}

	out->resolved_grp = grp;
	out->resolved_is_ul = is_ul ? 1 : 0;
	if (has_mac) {
		out->resolved_has_mac = 1;
		ether_addr_copy(out->resolved_mac, mac);
	}

	if (flow_blocked || (has_mac && dpi_mac_is_blocked_check(mac))) {
		out->flags |= AIROHA_ACNT_TGT_BYPASS_OFFLOAD;
		return;
	}

	if (q->egress_type == AIROHA_ACNT_EGRESS_CDM4) {
		if (dpi_grp_has_dir_rate_limit(grp, is_ul) ||
		    (has_mac && dpi_host_has_rate_limit(mac, is_ul))) {
			out->flags |= AIROHA_ACNT_TGT_BYPASS_OFFLOAD;
			atomic64_inc(&dpi_cdm4_bypass_flows);
			return;
		}
		if (has_mac)
			dpi_hw_host_get_or_alloc_slot(mac);
		return;
	}

	if (q->egress_type == AIROHA_ACNT_EGRESS_QDMA) {
		if (READ_ONCE(dpi_acnt_g0_slots) >= 62U)
			out->acnt_g0 = is_ul ? (u8)(grp - 1U) : (u8)(31U + grp - 1U);
		if (mwan_id >= 1U && mwan_id <= 15U &&
		    READ_ONCE(dpi_acnt_g1_slots) >= 30U)
			out->acnt_g1 = is_ul ? (u8)(mwan_id - 1U) :
				       (u8)(15U + mwan_id - 1U);
		if (has_mac && READ_ONCE(dpi_acnt_g2_slots) >= 126U) {
			int hslot = dpi_hw_host_get_or_alloc_slot(mac);

			if (hslot >= 0)
				out->acnt_g2 = is_ul ? (u8)hslot :
					       (u8)(DPI_HW_HOST_SLOTS + (u32)hslot);
		}
	}
}

static void dpi_acnt_report_ext_delta(const struct airoha_acnt_ext_delta *d)
{
	if (!d || (!d->packets && !d->bytes))
		return;

	atomic64_add(d->packets, &dpi_ext_acnt_pkts);
	atomic64_add(d->bytes, &dpi_ext_acnt_bytes);

	if (d->audit_grp >= 1 && d->audit_grp <= DPI_AUDIT_GRP_MAX) {
		struct dpi_group_entry *e = &dpi_groups[d->audit_grp];

		spin_lock_bh(&e->lock);
		if (d->is_ul) {
			e->ext_ul_pkts += d->packets;
			e->ext_ul_bytes += d->bytes;
		} else {
			e->ext_dl_pkts += d->packets;
			e->ext_dl_bytes += d->bytes;
		}
		spin_unlock_bh(&e->lock);
	}

	if (d->has_mac && is_valid_ether_addr(d->lan_mac)) {
		int slot;

		spin_lock_bh(&dpi_hw_hosts_lock);
		slot = dpi_hw_host_get_or_alloc_locked(d->lan_mac);
		if (slot >= 0) {
			struct dpi_hw_host_entry *h = &dpi_hw_hosts[slot];

			if (d->is_ul) {
				h->ext_ul_pkts += d->packets;
				h->ext_ul_bytes += d->bytes;
			} else {
				h->ext_dl_pkts += d->packets;
				h->ext_dl_bytes += d->bytes;
			}
			h->last_jiffies = jiffies;
		}
		spin_unlock_bh(&dpi_hw_hosts_lock);
	}
}

static struct airoha_acnt_dp_ops dpi_acnt_ops = {
	.abi_version = AIROHA_ACNT_DP_ABI_VERSION,
	.resolve_flow = dpi_acnt_resolve_flow,
	.report_ext_delta = dpi_acnt_report_ext_delta,
};
#endif

static int __init airoha_dpi_init(void)
{
	u32 i;
	int ret;

	dpi_hash_seed = get_random_u32();
	for (i = 0; i < DPI_FLOW_HASH_BUCKETS; i++)
		INIT_HLIST_HEAD(&dpi_flow_ht[i]);
	for (i = 0; i <= DPI_AUDIT_GRP_MAX; i++)
		spin_lock_init(&dpi_groups[i].lock);

	dpi_apps = kvcalloc(DPI_MAX_APPS, sizeof(*dpi_apps), GFP_KERNEL);
	dpi_app_ht = kvcalloc(DPI_APP_HASH_BUCKETS, sizeof(*dpi_app_ht), GFP_KERNEL);
	if (!dpi_apps || !dpi_app_ht) {
		kvfree(dpi_app_ht);
		dpi_app_ht = NULL;
		kvfree(dpi_apps);
		dpi_apps = NULL;
		return -ENOMEM;
	}
	for (i = 0; i < DPI_APP_HASH_BUCKETS; i++)
		INIT_HLIST_HEAD(&dpi_app_ht[i]);

	dpi_audit_ring = vzalloc(DPI_AUDIT_RING_SIZE * sizeof(*dpi_audit_ring));
	if (!dpi_audit_ring) {
		kvfree(dpi_app_ht);
		dpi_app_ht = NULL;
		kvfree(dpi_apps);
		dpi_apps = NULL;
		return -ENOMEM;
	}

	ret = dpi_npu_init();
	if (ret) {
		vfree(dpi_audit_ring);
		dpi_audit_ring = NULL;
		kvfree(dpi_app_ht);
		dpi_app_ht = NULL;
		kvfree(dpi_apps);
		dpi_apps = NULL;
		return ret;
	}

	ret = dpi_proc_init();
	if (ret) {
		dpi_npu_exit();
		vfree(dpi_audit_ring);
		dpi_audit_ring = NULL;
		kvfree(dpi_app_ht);
		dpi_app_ht = NULL;
		kvfree(dpi_apps);
		dpi_apps = NULL;
		return ret;
	}

	ret = nf_register_net_hooks(&init_net, dpi_nf_hooks, ARRAY_SIZE(dpi_nf_hooks));
	if (ret) {
		dpi_npu_exit();
		dpi_proc_exit();
		vfree(dpi_audit_ring);
		dpi_audit_ring = NULL;
		kvfree(dpi_app_ht);
		dpi_app_ht = NULL;
		kvfree(dpi_apps);
		dpi_apps = NULL;
		return ret;
	}

	INIT_DELAYED_WORK(&dpi_gc_work, dpi_gc_fn);
	schedule_delayed_work(&dpi_gc_work, msecs_to_jiffies(DPI_GC_INTERVAL_SEC * 1000));

#ifdef AIROHA_SOC_BUS_HAS_ACNT
	if (airoha_qdma_acnt_caps(&dpi_acnt_g0_slots, &dpi_acnt_g1_slots,
				  &dpi_acnt_g2_slots) == 0 &&
	    (dpi_acnt_g0_slots >= 62U || dpi_acnt_g2_slots >= 126U)) {
		if (airoha_register_acnt_dp_ops(&dpi_acnt_ops) == 0) {
			WRITE_ONCE(dpi_acnt_registered, true);
			pr_info("airoha-dpi: QDMA HW accounting active (G0=%u, G2=%u)\n",
				dpi_acnt_g0_slots, dpi_acnt_g2_slots);
			nf_flow_table_cleanup(NULL);
		} else {
			dpi_acnt_g0_slots = 0;
			dpi_acnt_g1_slots = 0;
			dpi_acnt_g2_slots = 0;
		}
	}
#endif

	pr_info("airoha-dpi: first-packet L7 DPI, QUIC SNI & audit engine loaded (dom_cap=%u, sig_cap=%u, apps_cap=%u)\n",
		DPI_MAX_DOM_RULES, DPI_MAX_SIG_RULES, DPI_MAX_APPS);
	return 0;
}

static void __exit airoha_dpi_exit(void)
{
	struct dpi_ruleset *old;
	struct dpi_wan_dev_list *old_wan;

	cancel_delayed_work_sync(&dpi_gc_work);
	nf_unregister_net_hooks(&init_net, dpi_nf_hooks, ARRAY_SIZE(dpi_nf_hooks));
#ifdef AIROHA_SOC_BUS_HAS_ACNT
	if (dpi_acnt_registered) {
		airoha_unregister_acnt_dp_ops(&dpi_acnt_ops);
		WRITE_ONCE(dpi_acnt_registered, false);
		WRITE_ONCE(dpi_acnt_g0_slots, 0);
		WRITE_ONCE(dpi_acnt_g1_slots, 0);
		WRITE_ONCE(dpi_acnt_g2_slots, 0);
	}
#endif
	dpi_npu_exit();
	dpi_proc_exit();

	mutex_lock(&dpi_rules_lock);
	old = rcu_dereference_protected(dpi_active_rs,
					lockdep_is_held(&dpi_rules_lock));
	rcu_assign_pointer(dpi_active_rs, NULL);
	mutex_unlock(&dpi_rules_lock);

	mutex_lock(&dpi_wan_devs_lock);
	old_wan = rcu_dereference_protected(dpi_wan_devs,
					    lockdep_is_held(&dpi_wan_devs_lock));
	rcu_assign_pointer(dpi_wan_devs, NULL);
	mutex_unlock(&dpi_wan_devs_lock);

	/* Drain any queued call_rcu() callbacks (hooks/proc/GC are already quiesced) */
	synchronize_rcu();
	rcu_barrier();
	dpi_ruleset_free(old);
	kfree(old_wan);
	dpi_clear_all_flows();
	vfree(dpi_audit_ring);
	dpi_audit_ring = NULL;
	kvfree(dpi_app_ht);
	dpi_app_ht = NULL;
	kvfree(dpi_apps);
	dpi_apps = NULL;
	dpi_app_count = 0;

	pr_info("airoha-dpi: unloaded\n");
}

module_init(airoha_dpi_init);
module_exit(airoha_dpi_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Airoha Open SoC Clean-Room Project");
MODULE_DESCRIPTION("Airoha clean-room first-packet L7 DPI, QUIC SNI, OpenAppFilter signature & audit ring engine");
MODULE_VERSION("1.0.0");
