/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Minimal, read-only Airoha SoC bus hand-off exported by the thin Linux
 * mainline host patch.  Out-of-tree drivers obtain this handle instead of
 * reaching into struct airoha_eth or duplicating MMIO mappings.
 */
#ifndef AIROHA_SOC_BUS_EXPORT_H
#define AIROHA_SOC_BUS_EXPORT_H

#include <linux/types.h>
#include <linux/device.h>
#include <linux/skbuff.h>
#include <linux/rcupdate.h>
#include <linux/errno.h>
#include <linux/bits.h>
#include <linux/in6.h>

#include "airoha_xpon_contract.h"
#include "airoha_wfo_contract.h"

#define AIROHA_SOC_BUS_HAS_WFO_STUB 1
#define AIROHA_SOC_BUS_HAS_ACNT 1
#define AIROHA_ACNT_DP_ABI_VERSION 0x20261222U
#define AIROHA_SOC_BUS_HAS_GDM2_RECOVERY 1

struct airoha_gdm2_recovery_stats {
	u32 p2_iq_pcnt;
	u32 mbi_terminates;
	u32 chn_retires;
	u32 pse_soft_resets;
	u32 iq_stall_events;
	u8 watchdog_enabled;
};

#define AIROHA_ACNT_G0_DISABLED 0x3fU
#define AIROHA_ACNT_G1_DISABLED 0x1fU
#define AIROHA_ACNT_G2_DISABLED 0x7fU

#define AIROHA_ACNT_TGT_BYPASS_OFFLOAD BIT(0)
#define AIROHA_ACNT_TGT_HAS_QID        BIT(1)
#define AIROHA_ACNT_TGT_QID_SHIFT      5
#define AIROHA_ACNT_TGT_QID_MASK       GENMASK(7, 5)

enum airoha_acnt_egress_type {
	AIROHA_ACNT_EGRESS_QDMA  = 0,
	AIROHA_ACNT_EGRESS_CDM4  = 1,
	AIROHA_ACNT_EGRESS_OTHER = 2,
};

struct airoha_acnt_flow_query {
	u8 family; /* AF_INET or AF_INET6 */
	u8 proto;  /* IPPROTO_TCP or IPPROTO_UDP */
	u8 egress_type; /* enum airoha_acnt_egress_type */
	u8 pse_port; /* FE_PSE_PORT_* */
	__be16 sport; /* pre-NAT ingress source port */
	__be16 dport; /* pre-NAT ingress dest port */
	int ingress_ifindex;
	int egress_ifindex;
	u8 wdma_band;
	u8 dst_mac[6];
	u16 wdma_wcid;
	union {
		struct {
			__be32 saddr;
			__be32 daddr;
		} v4;
		struct {
			struct in6_addr saddr;
			struct in6_addr daddr;
		} v6;
	};
};

struct airoha_acnt_target {
	u8 acnt_g0; /* 0..62 (0..14 on AN7552), or 0x3f disabled */
	u8 acnt_g1; /* 0..30, or 0x1f disabled */
	u8 acnt_g2; /* 0..126, or 0x7f disabled */
	u8 flags;   /* AIROHA_ACNT_TGT_* */
	u8 resolved_grp; /* 1..31 or 0 if unresolved */
	u8 resolved_is_ul; /* 1 = UL, 0 = DL */
	u8 resolved_has_mac; /* 1 = resolved_mac valid */
	u8 resolved_mac[6];
};

struct airoha_acnt_ext_delta {
	u8 audit_grp;   /* 1..31 or 0 if host-only */
	u8 is_ul;       /* 1 = UL, 0 = DL */
	u8 egress_type; /* enum airoha_acnt_egress_type */
	u8 has_mac;     /* 1 = lan_mac valid */
	u8 lan_mac[6];
	u64 packets;
	u64 bytes;
};

struct airoha_acnt_dp_ops {
	u32 abi_version;
	void (*resolve_flow)(const struct airoha_acnt_flow_query *q,
			     struct airoha_acnt_target *out);
	void (*report_ext_delta)(const struct airoha_acnt_ext_delta *delta);
};

#define AIROHA_SOC_BUS_ABI_VERSION 0x20261217U

struct airoha_soc_bus_export {
	u32 abi_version;
	u32 sizeof_bus;

	void __iomem *fe_base;
	void __iomem *qdma0_base;
	void __iomem *qdma1_base;
	struct device *dma_dev;

	/*
	 * QDMA1 (WAN/PON) transmit hook.  The hook attaches the 8-byte
	 * airoha_qdma_tx_msg built from the arguments and returns 0 on queueing
	 * or a negative errno. It CONSUMES the skb on every path: the skb stays
	 * owned by the host TX ring after success and is freed by the hook on
	 * error, so the caller must not free or dereference it afterwards.
	 * nodrop must be set for OMCI, PLOAM, MPCP, OAM, PPPoE discovery/LCP,
	 * ARP/ND and DHCP control traffic.
	 */
	int (*qdma1_tx_xpon)(struct sk_buff *skb, u16 gem_or_llid, u8 tcont,
			     u8 qid, bool oam, bool nodrop);

	/*
	 * Optional xPON receive observer.  The host driver invokes the
	 * callback after the packet is dequeued but before it is handed to the
	 * network stack.  The callback must not sleep and must not consume the
	 * skb.  The opaque context is returned on unregister.
	 */
	int (*qdma1_rx_register)(void (*cb)(struct sk_buff *skb, u32 meta0,
					    u32 meta1, void *ctx), void *ctx);
	void (*qdma1_rx_unregister)(void *ctx);

	/* PPE tc/flowtable setup delegate, WAN/GDM2 MAC programming & full SRAM+DRAM T-CONT eviction. */
	int (*ppe_setup_tc)(struct net_device *netdev, int type,
			    void *type_data);
	int (*set_xpon_mac_addr)(const uint8_t *addr);
	int (*ppe_evict_tcont)(u8 tcont_channel, u32 *evicted);

	/* RCU-protected xPON dataplane table. Read via airoha_get_xpon_dp_ops(). */
	struct airoha_xpon_dp_ops __rcu *xpon_dp_ops;

	/* RCU-protected WFO dataplane stub. Read via airoha_get_wfo_dp_ops(). */
	struct airoha_wfo_dp_ops __rcu *wfo_dp_ops;

	/* RCU-protected QDMA hardware accounting callback. */
	struct airoha_acnt_dp_ops __rcu *acnt_dp_ops;

	/* GDM2/MBI bus unlock, channel retire, and PSE Port-2 IQ watchdog. */
	int (*gdm2_mbi_quiesce)(bool retire_channels);
	int (*gdm2_mbi_resume)(void);
	int (*gdm2_get_recovery_stats)(struct airoha_gdm2_recovery_stats *out);
};

#if IS_ENABLED(CONFIG_AIROHA_SOC_BUS_EXPORT) || defined(AIROHA_SOC_BUS_INTERNAL)

const struct airoha_soc_bus_export *airoha_soc_bus_get(void);
void airoha_soc_bus_put(const struct airoha_soc_bus_export *bus);

int airoha_register_xpon_dp_ops(struct airoha_xpon_dp_ops *ops);
void airoha_unregister_xpon_dp_ops(struct airoha_xpon_dp_ops *ops);
struct airoha_xpon_dp_ops *airoha_get_xpon_dp_ops(void);

int airoha_register_wfo_dp_ops(struct airoha_wfo_dp_ops *ops);
void airoha_unregister_wfo_dp_ops(struct airoha_wfo_dp_ops *ops);
struct airoha_wfo_dp_ops *airoha_get_wfo_dp_ops(void);

int airoha_register_acnt_dp_ops(struct airoha_acnt_dp_ops *ops);
void airoha_unregister_acnt_dp_ops(struct airoha_acnt_dp_ops *ops);
struct airoha_acnt_dp_ops *airoha_get_acnt_dp_ops(void);
int airoha_acnt_report_ext_delta(const struct airoha_acnt_ext_delta *delta);

int airoha_qdma_acnt_caps(u32 *g0_slots, u32 *g1_slots, u32 *g2_slots);
int airoha_qdma_acnt_read(u8 qdma_idx, u8 grp, u16 idx, u64 *packets,
			  u64 *bytes);
int airoha_qdma_acnt_clear(u8 qdma_idx, u8 grp, u16 idx);
int airoha_qdma_acnt_read_all(u8 grp, u16 idx, u64 *packets, u64 *bytes);
int airoha_qdma_acnt_clear_all(u8 grp, u16 idx);

#else

static inline const struct airoha_soc_bus_export *airoha_soc_bus_get(void)
{
	return NULL;
}

static inline void airoha_soc_bus_put(const struct airoha_soc_bus_export *bus)
{
	(void)bus;
}

static inline int airoha_register_xpon_dp_ops(struct airoha_xpon_dp_ops *ops)
{
	(void)ops;
	return -ENODEV;
}

static inline void airoha_unregister_xpon_dp_ops(struct airoha_xpon_dp_ops *ops)
{
	(void)ops;
}

static inline struct airoha_xpon_dp_ops *airoha_get_xpon_dp_ops(void)
{
	return NULL;
}

static inline int airoha_register_wfo_dp_ops(struct airoha_wfo_dp_ops *ops)
{
	(void)ops;
	return -ENODEV;
}

static inline void airoha_unregister_wfo_dp_ops(struct airoha_wfo_dp_ops *ops)
{
	(void)ops;
}

static inline struct airoha_wfo_dp_ops *airoha_get_wfo_dp_ops(void)
{
	return NULL;
}

static inline int airoha_register_acnt_dp_ops(struct airoha_acnt_dp_ops *ops)
{
	(void)ops;
	return -ENODEV;
}

static inline void airoha_unregister_acnt_dp_ops(struct airoha_acnt_dp_ops *ops)
{
	(void)ops;
}

static inline struct airoha_acnt_dp_ops *airoha_get_acnt_dp_ops(void)
{
	return NULL;
}

static inline int
airoha_acnt_report_ext_delta(const struct airoha_acnt_ext_delta *delta)
{
	(void)delta;
	return -ENODEV;
}

static inline int airoha_qdma_acnt_caps(u32 *g0_slots, u32 *g1_slots,
					u32 *g2_slots)
{
	(void)g0_slots;
	(void)g1_slots;
	(void)g2_slots;
	return -ENODEV;
}

static inline int airoha_qdma_acnt_read(u8 qdma_idx, u8 grp, u16 idx,
					u64 *packets, u64 *bytes)
{
	(void)qdma_idx;
	(void)grp;
	(void)idx;
	(void)packets;
	(void)bytes;
	return -ENODEV;
}

static inline int airoha_qdma_acnt_clear(u8 qdma_idx, u8 grp, u16 idx)
{
	(void)qdma_idx;
	(void)grp;
	(void)idx;
	return -ENODEV;
}

static inline int airoha_qdma_acnt_read_all(u8 grp, u16 idx, u64 *packets,
					    u64 *bytes)
{
	(void)grp;
	(void)idx;
	(void)packets;
	(void)bytes;
	return -ENODEV;
}

static inline int airoha_qdma_acnt_clear_all(u8 grp, u16 idx)
{
	(void)grp;
	(void)idx;
	return -ENODEV;
}

#endif

#endif /* AIROHA_SOC_BUS_EXPORT_H */