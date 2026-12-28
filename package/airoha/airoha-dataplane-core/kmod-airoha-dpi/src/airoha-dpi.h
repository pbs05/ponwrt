// SPDX-License-Identifier: GPL-2.0-only
#ifndef _AIROHA_DPI_H
#define _AIROHA_DPI_H

#include <linux/types.h>
#include <linux/atomic.h>
#include <linux/list.h>
#include <linux/rcupdate.h>
#include <linux/spinlock.h>
#include <linux/mutex.h>
#include <linux/in.h>
#include <linux/in6.h>

struct nf_conn;

/*
 * Upper 8 bits of ct->mark (0xff000000) are reserved for DPI/QoS classification,
 * leaving lower 24 bits (0x00ffffff), including MultiWAN [23:16], untouched.
 */
#define DPI_MARK_MASK		0xff000000U
#define DPI_MARK_DONE		0x80000000U	/* Ready for hardware flow offload */
#define DPI_MARK_BT		0x40000000U	/* BitTorrent / DHT / uTP / Bulk P2P */
#define DPI_MARK_EXEMPT		0x20000000U	/* Allowlisted from bulk demotion */
#define DPI_MARK_MANUAL		0x10000000U	/* Pinned manually via cockpit */
#define DPI_MARK_COS_VALID	0x08000000U	/* CoS nibble [26:24] carries override */
#define DPI_MARK_COS_SHIFT	24U
#define DPI_MARK_COS_MASK	0x07000000U
/*
 * Persistent block state encoded strictly inside upper byte [31:24]:
 * DPI_MARK_DONE=0, DPI_MARK_COS_VALID=0, COS_BITS=epoch (1..7).
 * Disjoint from all valid CoS marks (which require DPI_MARK_COS_VALID=1),
 * unclassified marks (COS_BITS=0), and lower 24 bits (MultiWAN/policy routing).
 * Cycling epoch 1..7 when any block rule is removed prevents evicted flows
 * from being permanently blackholed after selective unblocking.
 */
#define DPI_MARK_BLOCKED_MASK	(DPI_MARK_DONE | DPI_MARK_COS_VALID | DPI_MARK_COS_MASK)
#define DPI_MARK_BLOCKED_VAL(ep) (((u32)((ep) & 0x7U)) << DPI_MARK_COS_SHIFT)

static inline u8 dpi_ct_blocked_epoch(u32 mark)
{
	if ((mark & (DPI_MARK_DONE | DPI_MARK_COS_VALID)) != 0)
		return 0;
	return (u8)((mark & DPI_MARK_COS_MASK) >> DPI_MARK_COS_SHIFT);
}

static inline bool dpi_ct_is_blocked_mark(u32 mark)
{
	return dpi_ct_blocked_epoch(mark) != 0;
}

enum dpi_source_kind {
	DPI_SRC_NONE = 0,
	DPI_SRC_TLS_SNI,
	DPI_SRC_HTTP_HOST,
	DPI_SRC_OAF_BYTES,
	DPI_SRC_BT_DPI,
	DPI_SRC_PORT_SIG,
	DPI_SRC_ELEPHANT,
	DPI_SRC_PPS_GUARD,
	DPI_SRC_MANUAL,
	DPI_SRC_EXEMPT,
	DPI_SRC_NFT_RULE,
	DPI_SRC_QUIC_SNI,
	DPI_SRC_AUDIT_SNI,
	DPI_SRC_AUDIT_DNS,
};

#define DPI_APP_ID_LEN		32
#define DPI_APP_NAME_LEN	48
#define DPI_HOST_LEN		96
#define DPI_DOM_HASH_BITS	13
#define DPI_DOM_HASH_BUCKETS	(1U << DPI_DOM_HASH_BITS)
#define DPI_APP_HASH_BITS	12
#define DPI_APP_HASH_BUCKETS	(1U << DPI_APP_HASH_BITS)
#define DPI_FLOW_HASH_BITS	8
#define DPI_FLOW_HASH_BUCKETS	(1U << DPI_FLOW_HASH_BITS)
#define DPI_MAX_FLOWS		4096U
#define DPI_MAX_DUMP_FLOWS	512U
#define DPI_MAX_SIG_RULES	2048U
#define DPI_MAX_DOM_RULES	24576U
#define DPI_MAX_APPS		16384U
#define DPI_MAX_EXEMPT		64U
#define DPI_MAX_BLOCKED_MACS	64U
#define DPI_MAX_HOST_LIMITS	128U
#define DPI_HW_HOST_SLOTS	63U
#define DPI_MAX_RATE_KBPS	10000000U
#define DPI_GROUP_LABEL_LEN	48U
#define DPI_MAX_BYTE_CHECKS	8U
#define DPI_MAX_LITERAL_LEN	48U
#define DPI_PAYLOAD_CAP		1500U

/* Reserved QoS/audit groups (1..31; 0 = unassigned) */
#define DPI_AUDIT_GRP_MAX	31U
#define DPI_AUDIT_GRP_BT	25U
#define DPI_AUDIT_GRP_ELEPHANT	26U
#define DPI_AUDIT_GRP_PPS	27U
#define DPI_AUDIT_GRP_MANUAL	28U
#define DPI_AUDIT_GRP_OTHER	31U

#define DPI_COS_AUDIT		255U
#define DPI_COS_BLOCK		254U

static inline int dpi_cos_to_user(u8 cos)
{
	if (cos <= 7)
		return (int)cos;
	if (cos == DPI_COS_BLOCK)
		return -2;
	return -1;
}

#define DPI_AUDIT_RING_SIZE	4096U
#define DPI_AUDIT_RING_MASK	(DPI_AUDIT_RING_SIZE - 1U)
#define DPI_DNS_DEDUP_SLOTS	256U
#define DPI_DNS_DEDUP_SEC	60U

struct dpi_config {
	bool enabled;
	bool anti_bt;
	bool audit_enabled;
	bool audit_quic;
	bool audit_dns;
	u8 bt_cos;
	u8 elephant_cos;
	u8 pps_guard_cos;
	u8 default_cos;
	u16 dpi_max_pkts;
	u16 elephant_max_pkts;
	u32 elephant_bytes;
	u32 pps_guard_pps;
};

struct dpi_stats {
	atomic64_t pkts_inspected;
	atomic64_t flows_classified;
	atomic64_t sni_hits;
	atomic64_t quic_hits;
	atomic64_t http_hits;
	atomic64_t oaf_hits;
	atomic64_t bt_hits;
	atomic64_t webrtc_p2p_hits;
	atomic64_t p2p_swarm_hits;
	atomic64_t port_hits;
	atomic64_t elephant_hits;
	atomic64_t pps_guard_hits;
	atomic64_t manual_overrides;
	atomic64_t audit_events;
	atomic64_t blocked_flows;
	atomic64_t blocked_pkts;
	atomic64_t blocked_bytes;
	atomic64_t blocked_grp_pkts[DPI_AUDIT_GRP_MAX + 1];
	atomic64_t blocked_grp_bytes[DPI_AUDIT_GRP_MAX + 1];
};

struct dpi_app_stat {
	struct hlist_node id_hnode;
	u32 id_hash;
	u16 slot;
	u8 cos;
	u8 source;
	u8 audit_grp;
	u8 blocked;
	char app_id[DPI_APP_ID_LEN];
	char app_name[DPI_APP_NAME_LEN];
	atomic64_t hits;
	atomic64_t bytes;
	atomic64_t blocked_pkts;
	atomic64_t blocked_bytes;
};

struct dpi_dom_rule {
	struct hlist_node hnode;
	u32 hash;
	u16 app_slot;
	u8 cos;
	u8 audit_grp;
	u8 blocked;
	u8 dom_len;
	char domain[DPI_HOST_LEN];
};

struct dpi_byte_check {
	u16 offset;
	u8 value;
};

struct dpi_sig_rule {
	u16 app_slot;
	u8 cos;
	u8 audit_grp;
	u8 blocked;
	u8 is_limit;	/* explicit custom app_limit (lim_*) rule: overrides passive cat 1..10 */
	u8 proto;	/* 0 = any, IPPROTO_TCP, IPPROTO_UDP */
	u16 port_min;
	u16 port_max;
	u16 min_len;
	u16 max_len;
	u8 n_bytes;
	u8 lit_len;
	struct dpi_byte_check bytes[DPI_MAX_BYTE_CHECKS];
	u8 literal[DPI_MAX_LITERAL_LEN];
};

struct dpi_exempt_rule {
	u8 family;	/* AF_INET or AF_INET6 */
	u8 prefix_len;
	union {
		__be32 v4;
		struct in6_addr v6;
	} addr;
};

struct dpi_staged_app_meta {
	u8 seen;
	u8 source;
	char app_name[DPI_APP_NAME_LEN];
};

struct dpi_ruleset {
	struct rcu_head rcu;
	u32 gen;
	struct hlist_head dom_ht[DPI_DOM_HASH_BUCKETS];
	struct dpi_dom_rule *doms;
	u32 n_doms;
	struct dpi_sig_rule *sigs;
	u32 n_sigs;
	struct dpi_exempt_rule *exempts;
	u32 n_exempts;
	u32 block_grp_mask;
	u32 n_blocked_doms;
	u32 n_blocked_sigs;
	u32 n_limit_port_sigs;
	/* Wildcard protocol-wide fallback (Global UDP / TCP cap or block) */
	u8 proto_udp_grp;
	u8 proto_udp_blocked;
	u16 proto_udp_app_slot;
	u8 proto_tcp_grp;
	u8 proto_tcp_blocked;
	u16 proto_tcp_app_slot;
	u32 staged_app_mark;
	struct dpi_staged_app_meta *staged_apps;
};

static inline bool dpi_ruleset_has_blocks(const struct dpi_ruleset *rs)
{
	return rs && (rs->n_blocked_doms || rs->n_blocked_sigs ||
		      rs->block_grp_mask || rs->proto_udp_blocked ||
		      rs->proto_tcp_blocked);
}

struct dpi_tuple_key {
	u8 family;	/* AF_INET or AF_INET6 */
	u8 proto;	/* IPPROTO_TCP or IPPROTO_UDP */
	__be16 sport;
	__be16 dport;
	u16 pad;
	union {
		struct {
			__be32 src;
			__be32 dst;
		} v4;
		struct {
			struct in6_addr src;
			struct in6_addr dst;
		} v6;
	} ip;
};

struct dpi_flow_entry {
	struct hlist_node hnode;
	struct dpi_tuple_key key;
	u32 hash;
	u16 app_slot;
	u16 dtls_appdata_bytes;
	u8 cos;
	u8 manual_cos;
	u8 source;
	u8 audit_grp;
	u8 flags;	/* bit0=done, bit1=bt, bit2=manual, bit3=exempt, bit4=cos_valid, bit5=blocked, bit6=l7_seen, bit7=mac_blocked */
	u8 p2p_flags;	/* WebRTC STUN/DTLS/SRTP & bulk packet state */
	u8 dtls_bulk_pkts;
	u8 lan_mac[6];
	bool has_mac;
	bool audit_logged;
	u32 pkts;
	u64 bytes;
	unsigned long last_jiffies;
	unsigned long pps_window_start;
	u32 pps_window_pkts;
	u32 peak_pps;
	char host[DPI_HOST_LEN];
};

#define DPI_FFLAG_DONE		BIT(0)
#define DPI_FFLAG_BT		BIT(1)
#define DPI_FFLAG_MANUAL	BIT(2)
#define DPI_FFLAG_EXEMPT	BIT(3)
#define DPI_FFLAG_COS_VALID	BIT(4)
#define DPI_FFLAG_BLOCKED	BIT(5)
#define DPI_FFLAG_L7_SEEN	BIT(6)
#define DPI_FFLAG_MAC_BLOCKED	BIT(7)
#define DPI_FFLAG_ANY_BLOCKED	(DPI_FFLAG_BLOCKED | DPI_FFLAG_MAC_BLOCKED)

struct dpi_blocked_mac_entry {
	u8 mac[6];
	u64 blocked_pkts;
	u64 blocked_bytes;
};

struct dpi_group_entry {
	spinlock_t lock;
	char label[DPI_GROUP_LABEL_LEN];
	u32 ul_kbps;
	u32 dl_kbps;
	u64 ul_tokens;
	u64 ul_last_ns;
	u64 dl_tokens;
	u64 dl_last_ns;
	u64 ul_pkts;
	u64 ul_bytes;
	u64 ul_drops;
	u64 dl_pkts;
	u64 dl_bytes;
	u64 dl_drops;
	u64 ext_ul_pkts;
	u64 ext_ul_bytes;
	u64 ext_dl_pkts;
	u64 ext_dl_bytes;
};

struct dpi_host_limit_entry {
	bool used;
	u8 mac[6];
	u32 up_kbps;
	u32 down_kbps;
	u64 tx_tokens;
	u64 tx_last_ns;
	u64 rx_tokens;
	u64 rx_last_ns;
	u64 tx_pkts;
	u64 tx_bytes;
	u64 tx_drops;
	u64 rx_pkts;
	u64 rx_bytes;
	u64 rx_drops;
};

struct dpi_hw_host_entry {
	bool used;
	u8 mac[6];
	unsigned long last_jiffies;
	u64 cpu_ul_pkts;
	u64 cpu_ul_bytes;
	u64 cpu_dl_pkts;
	u64 cpu_dl_bytes;
	u64 ext_ul_pkts;
	u64 ext_ul_bytes;
	u64 ext_dl_pkts;
	u64 ext_dl_bytes;
};

#define DPI_P2P_STUN		BIT(0)	/* RFC 5389 STUN magic 0x2112A442 observed */
#define DPI_P2P_DTLS_HS		BIT(1)	/* RFC 6347 DTLS handshake observed */
#define DPI_P2P_DTLS_DATA	BIT(2)	/* DTLS Application Data observed */
#define DPI_P2P_SRTP		BIT(3)	/* RFC 7983 SRTP/SRTCP media observed (VoIP exempt) */
#define DPI_P2P_BULK_PKT	BIT(4)	/* Large bulk payload (>= 900B) observed */

#define DPI_P2P_EXT_MAX_PKTS	48U	/* Extended UDP window for STUN+DTLS DataChannel */
#define DPI_P2P_BULK_PKT_LEN	900U	/* Bulk datagram threshold (bytes) */

struct dpi_udp_probe {
	bool is_stun;
	bool is_dtls_hs;
	bool is_dtls_app;
	bool is_dtls13_cand;
	bool is_srtp_cand;
	u8 dtls_app_bulk;
	u16 dtls_app_bytes;
};

struct dpi_match_result {
	bool matched;
	bool is_bt;
	bool blocked;
	u8 cos;
	u8 source;
	u8 host_source;	/* source of extracted host even if no QoS rule matched */
	u8 audit_grp;
	u16 app_slot;
	char host[DPI_HOST_LEN];
};

struct dpi_audit_event {
	u64 seq;
	s64 ts_sec;
	u8 family;
	u8 proto;
	u8 cos;
	u8 source;
	u8 audit_grp;
	u8 has_mac;
	u8 lan_mac[6];
	__be16 sport;
	__be16 dport;
	union {
		struct {
			__be32 src;
			__be32 dst;
		} v4;
		struct {
			struct in6_addr src;
			struct in6_addr dst;
		} v6;
	} ip;
	u64 bytes;
	char app_id[DPI_APP_ID_LEN];
	char app_name[DPI_APP_NAME_LEN];
	char host[DPI_HOST_LEN];
};

/* Shared globals (defined in dpi_main.c) */
extern struct dpi_config dpi_cfg;
extern struct dpi_stats dpi_st;
extern struct dpi_ruleset __rcu *dpi_active_rs;
extern struct mutex dpi_rules_lock;

extern spinlock_t dpi_apps_lock;
extern struct dpi_app_stat *dpi_apps;
extern u32 dpi_app_count;

extern spinlock_t dpi_flow_lock;
extern struct hlist_head dpi_flow_ht[DPI_FLOW_HASH_BUCKETS];
extern u32 dpi_flow_count;
extern u8 dpi_block_epoch;
extern struct dpi_blocked_mac_entry dpi_blocked_macs[DPI_MAX_BLOCKED_MACS];
extern u32 dpi_blocked_mac_count;

extern struct dpi_group_entry dpi_groups[DPI_AUDIT_GRP_MAX + 1];
extern atomic_t dpi_rate_grp_mask;

extern spinlock_t dpi_host_lim_lock;
extern struct dpi_host_limit_entry dpi_host_limits[DPI_MAX_HOST_LIMITS];
extern atomic_t dpi_host_lim_count;

extern spinlock_t dpi_hw_hosts_lock;
extern struct dpi_hw_host_entry dpi_hw_hosts[DPI_HW_HOST_SLOTS];

extern atomic64_t dpi_ext_acnt_pkts;
extern atomic64_t dpi_ext_acnt_bytes;
extern atomic64_t dpi_cdm4_bypass_flows;

extern spinlock_t dpi_audit_lock;
extern struct dpi_audit_event *dpi_audit_ring;
extern u64 dpi_audit_next_seq;
extern u32 dpi_audit_count;

/* dpi_main.c helpers */
const char *dpi_source_name(u8 src);
u16 dpi_stage_app(struct dpi_ruleset *rs, const char *app_id,
		  const char *app_name, u8 cos, u8 src, u8 audit_grp);
void dpi_rollback_staged_apps(u32 mark);
void dpi_commit_app_metadata(struct dpi_ruleset *rs);
void dpi_record_app_hit(u16 app_slot, u64 bytes);
void dpi_record_block(u16 app_slot, u8 audit_grp, u64 bytes, bool new_flow);
void dpi_reset_block_stats(void);
void dpi_reset_stats_all(void);
void dpi_clear_all_flows(void);
void dpi_rebind_flows_ruleset(const struct dpi_ruleset *old_rs,
			      const struct dpi_ruleset *new_rs);
void dpi_set_blocked_macs(const u8 (*macs)[6], u32 count);
bool dpi_grp_is_rate_limited(u8 grp);
u32 dpi_active_group_rate_count(void);
void dpi_group_clear_all(void);
void dpi_group_clear_rates(void);
void dpi_group_reset_counters(void);
void dpi_group_set_label(u8 grp, const char *label);
bool dpi_group_set_rate(u8 grp, u32 ul_kbps, u32 dl_kbps);
void dpi_teardown_rate_limited_flows(u32 grp_mask);
bool dpi_host_mac_is_limited(const u8 *mac);
void dpi_host_limits_clear(void);
void dpi_host_limits_reset_counters(void);
void dpi_host_limits_reset_mac(const u8 *mac);
int dpi_host_limits_add(const u8 *mac, u32 up_kbps, u32 down_kbps, bool *need_teardown);
void dpi_host_limits_del(const u8 *mac);
void dpi_teardown_host_limited_flows(void);
bool dpi_hw_acnt_g0_active(void);
bool dpi_hw_acnt_g2_active(void);
void dpi_hw_acnt_get_caps(u32 *g0_slots, u32 *g1_slots, u32 *g2_slots);
int dpi_hw_acnt_read_all(u8 grp, u16 idx, u64 *packets, u64 *bytes);
int dpi_hw_acnt_clear_all(u8 grp, u16 idx);
void dpi_hw_hosts_clear(void);
void dpi_hw_hosts_reset_counters(void);
void dpi_clear_audit_ring(void);
void dpi_audit_emit(const struct dpi_tuple_key *key, const u8 *lan_mac,
		    bool has_mac, u8 cos, u8 source, u8 audit_grp,
		    u16 app_slot, const char *host, u64 bytes);
struct dpi_flow_entry *dpi_flow_lookup_locked(const struct dpi_tuple_key *key, u32 hash);
struct dpi_flow_entry *dpi_flow_upsert_locked(const struct dpi_tuple_key *key, u32 hash);
u32 dpi_tuple_hash(const struct dpi_tuple_key *key);
void dpi_ct_mark_update(struct nf_conn *ct, u32 set_bits, u32 clear_bits);

/* dpi_parse.c helpers */
u32 dpi_domain_hash(const char *s, size_t len);
bool dpi_dom_rule_is_blocked(const struct dpi_ruleset *rs,
			     const struct dpi_dom_rule *r);
const struct dpi_dom_rule *dpi_lookup_domain_suffix(const struct dpi_ruleset *rs,
						    const char *host, size_t len);
bool dpi_is_exempt_rcu(const struct dpi_ruleset *rs, const struct dpi_tuple_key *key);
size_t dpi_extract_dns_qname(const u8 *data, size_t len, char *out, size_t out_cap);
bool dpi_is_p2p_excluded_port(u16 sport, u16 dport);
bool dpi_is_critical_proto_port(u8 proto, u16 sport, u16 dport);
void dpi_probe_webrtc_udp(u16 sport, u16 dport,
			  const u8 *data, size_t len,
			  struct dpi_udp_probe *out);
void dpi_inspect_port_bsig(const struct dpi_ruleset *rs,
			   u8 proto, u16 sport, u16 dport,
			   struct dpi_match_result *res);
void dpi_inspect_payload(const struct dpi_ruleset *rs,
			 u8 proto, u16 sport, u16 dport,
			 const u8 *payload, size_t len,
			 u8 *quic_work_buf, size_t quic_work_cap,
			 bool anti_bt, u8 bt_cos, bool allow_quic,
			 struct dpi_match_result *res);

struct seq_file;
struct file;

/* dpi_proc.c helpers */
int dpi_proc_init(void);
void dpi_proc_exit(void);
void dpi_ruleset_free(struct dpi_ruleset *rs);

/* dpi_npu.c helpers (optional OpenNPU RV32 L7 DPI & Audit Aggregator offload) */
int dpi_npu_init(void);
void dpi_npu_exit(void);
void dpi_npu_enqueue_audit(const u8 mac[6], u8 grp_id, u8 l7_proto,
			   u32 rx_bytes, u32 tx_bytes);
void dpi_npu_schedule_rule_sync(void);
int dpi_npu_offload_show(struct seq_file *m, void *v);
ssize_t dpi_npu_offload_write(struct file *file, const char __user *ubuf,
			      size_t count, loff_t *ppos);

#endif /* _AIROHA_DPI_H */
