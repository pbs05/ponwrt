/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __ZX279132_PON_NP_H
#define __ZX279132_PON_NP_H

#include <linux/types.h>

struct napi_struct;
struct net_device;
struct sk_buff;
enum tc_setup_type;

struct zx279132_pon_np_ops {
	void (*rx_omci)(void *priv, const u8 *data, unsigned int len,
			u16 gem_id);
	void (*rx_data)(void *priv, struct napi_struct *napi,
			const u8 *data, unsigned int len,
			int src_port, u32 w0, u32 w1, u32 w2, u32 w3);
	void (*set_tx_queue)(void *priv, bool stop);
	bool (*is_pon_netdev)(void *priv, const struct net_device *dev);
	bool (*lookup_offload_bearer)(void *priv, u16 vid, u8 pbit,
				      u8 *tcont_idx, u16 *gem_id);
};

int zx279132_eth_pon_hw_prepare(void);
int zx279132_eth_pon_register(const struct zx279132_pon_np_ops *ops,
			      void *priv);
void zx279132_eth_pon_unregister(void *priv);
int zx279132_eth_pon_xmit_omci(const void *pdu, unsigned int len, u16 gem_id);
int zx279132_eth_pon_xmit_data(struct sk_buff *skb, u8 tcont, u8 queue,
			       u16 gem_id, bool unicast, bool xmit_more);
int zx279132_eth_pon_setup_tc(struct net_device *dev,
			      enum tc_setup_type type, void *type_data);
void zx279132_eth_pon_offload_flush(void);
u32 zx279132_eth_nppt_read(u32 off);

#endif /* __ZX279132_PON_NP_H */
