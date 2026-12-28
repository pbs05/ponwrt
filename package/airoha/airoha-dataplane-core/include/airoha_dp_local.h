/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Module-local cross-module API shared by the Airoha dataplane kernel
 * modules in this package tree.  This is NOT the shared ABI owned by
 * airoha-soc-specs; it only links kmod-airoha-pppe-ext and kmod-airoha-ifc-qos
 * inside airoha-dataplane-core.
 */
#ifndef AIROHA_DP_LOCAL_H
#define AIROHA_DP_LOCAL_H

#include <linux/types.h>
#include <linux/netdevice.h>

struct airoha_ppe_overview {
	u32 entries;		/* valid entries across both projects */
	u32 sram_used;
	u32 dram_used;
	u32 unbind_age;		/* seconds, as programmed in PPE_UNB_AGE */
	u8 ppe2_present;
};

/* Exported by kmod-airoha-ppe-ext, resolved by ifc-qos via symbol_get(). */
int airoha_ppe_overview_get(struct airoha_ppe_overview *out);

enum airoha_ppe_egress_kind {
	AIROHA_PPE_EGRESS_LAN = 0,	/* MT7530 switch port on GDM1 */
	AIROHA_PPE_EGRESS_SERDES,	/* high speed SerDes on GDM3/GDM4 */
	AIROHA_PPE_EGRESS_WIFI,		/* WDMA / NPU wireless path */
	AIROHA_PPE_EGRESS_XPON,		/* GDM2 via QDMA1 HW_FWD */
};

/*
 * Flow description consumed by airoha_ppe_flow_commit().  For the XPON
 * egress the driver resolves the GEM/LLID and T-CONT through the RCU
 * protected airoha_xpon_dp_ops table (wan_dev + uni_vid + dscp).
 */
struct airoha_ppe_flow {
	u32 foe_idx;			/* in: hardware slot 0..total-1 */
	u8 pkt_type;			/* enum airoha_foe_pkt_type */
	u8 egress;			/* enum airoha_ppe_egress_kind */
	u8 qos_queue;			/* QDMA egress queue 0..7 */
	u8 shaper_id;			/* qmap.ts_id */
	u8 egress_dscp;
	bool is_bridge;			/* bridged IP 5T flow: must keep bfib1.ttl = 0 */
	bool preserve_pbit;
	bool enable_ds_hqos;
	u16 accounting_group;

	/* LAN / SerDes / Wi-Fi egress parameters */
	u8 dsa_port;			/* 1..4 for MT7530 */
	u8 serdes_chan;			/* 10..12 */
	u8 arbiter_slot;		/* iblk2.nbq */
	u8 gdm_id;			/* 3 or 4 */
	bool is_wan_role;
	bool wifi_ratelimit;
	u8 band_idx;			/* 0 / 1 -> nbq 10 / 11 */
	u16 wcid;
	u16 wifi_info_word;

	/* PON egress resolution input */
	struct net_device *wan_dev;
	u16 uni_vid;

	/* Common L2 egress */
	u16 egress_vid1;
	u16 egress_vid2;
	u16 outer_tpid;
	u8 vlan_count;
	u8 vpm_mode;
	bool has_pppoe;
	u16 pppoe_sid;
	u16 smac_idx_word;

	/* L2_BRIDGE match key */
	u8 in_dmac[6];
	u8 in_smac[6];
	u16 in_vid;
	u16 in_sptag;

	/* IPv4 HNAPT key / translation */
	u32 sip, dip;
	u16 sport, dport;
	u32 new_sip, new_dip;
	u16 new_sport, new_dport;

	/* IPv6 5T key */
	u8 ipv6_sip[16];
	u8 ipv6_dip[16];

	/* Output L2 header template (IPv4 / IPv6 entries) */
	u8 out_dmac[6];
	u8 out_smac[6];
};

/* Export by kmod-airoha-ppe-ext. */
int airoha_ppe_flow_commit(const struct airoha_ppe_flow *flow);
int airoha_ppe_flow_remove(u32 foe_idx);

#define AIROHA_PPE_MAX_SRCMAC_RULES	32U
#define AIROHA_PPE_SRCMAC_WAN_LEN	16U

struct airoha_ppe_srcmac_rule {
	bool used;
	u8 mac[6];
	char wan[AIROHA_PPE_SRCMAC_WAN_LEN];
};

int airoha_ppe_srcmac_set(const u8 *mac, const char *wan_ifname);
int airoha_ppe_srcmac_del(const u8 *mac);
int airoha_ppe_srcmac_lookup(const u8 *mac, char *wan_out, size_t out_len);

/* Export by kmod-airoha-ifc-qos. */
int airoha_ifc_set_omci_gem(u16 gem);

#endif /* AIROHA_DP_LOCAL_H */
