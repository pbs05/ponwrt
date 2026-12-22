// SPDX-License-Identifier: GPL-2.0-only

#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/rtnetlink.h>
#include <net/genetlink.h>

#include "zx279131-xpon-private.h"

static LIST_HEAD(zx_xpon_instances);
static DEFINE_MUTEX(zx_xpon_instances_lock);

static struct genl_family zx_xpon_genl_family;

static const char *zx_xpon_lifecycle_name(enum zx_xpon_lifecycle state)
{
	switch (state) {
	case ZX_XPON_STOPPED:
		return "stopped";
	case ZX_XPON_WAIT_OPTICAL_SIGNAL:
		return "wait-optical-signal";
	case ZX_XPON_PMA_CONFIGURED:
		return "pma-configured";
	case ZX_XPON_WAIT_LINE_SYNC:
		return "wait-line-sync";
	case ZX_XPON_PROTOCOL_ACTIVATING:
		return "protocol-activating";
	case ZX_XPON_OPERATIONAL:
		return "operational";
	case ZX_XPON_ERROR:
		return "error";
	default:
		return "invalid";
	}
}

static const char *zx_xgpon_onu_state_name(enum zx_xgpon_onu_state state)
{
	switch (state) {
	case ZX_XGPON_O1:
		return "O1";
	case ZX_XGPON_O2_3:
		return "O2_3";
	case ZX_XGPON_O4:
		return "O4";
	case ZX_XGPON_O5:
		return "O5";
	case ZX_XGPON_O6:
		return "O6";
	case ZX_XGPON_O7:
		return "O7";
	default:
		return "unknown";
	}
}

static const char *calibration_name(enum zx_bosa_cal_state state)
{
	switch (state) {
	case ZX_BOSA_CAL_READY:
		return "ready";
	case ZX_BOSA_CAL_MISSING:
		return "missing";
	case ZX_BOSA_CAL_INVALID:
		return "invalid";
	case ZX_BOSA_CAL_NOT_REQUIRED:
		return "not-required";
	default:
		return "unknown";
	}
}

static struct zx_xpon *zx_xpon_find_locked(struct net *net, u32 ifindex)
{
	struct zx_xpon *xpon;

	list_for_each_entry(xpon, &zx_xpon_instances, netlink_node)
		if (dev_net(xpon->pon_netdev) == net &&
		    xpon->pon_netdev->ifindex == ifindex)
			return xpon;
	return NULL;
}

static int zx_xpon_genl_get_line(struct sk_buff *skb, struct genl_info *info)
{
	struct zx_xpon *xpon;
	struct sk_buff *reply;
	void *header;
	enum airoha_xpon_mode configured_mode;
	enum airoha_xpon_mode active_mode = 0;
	bool active_mode_valid;
	u32 ifindex;
	int ret;

	if (!info->attrs[AIROHA_XPON_ATTR_IFINDEX])
		return -EINVAL;
	ifindex = nla_get_u32(info->attrs[AIROHA_XPON_ATTR_IFINDEX]);

	mutex_lock(&zx_xpon_instances_lock);
	xpon = zx_xpon_find_locked(genl_info_net(info), ifindex);
	if (!xpon) {
		mutex_unlock(&zx_xpon_instances_lock);
		return -ENODEV;
	}
	mutex_lock(&xpon->state_lock);
	configured_mode = xpon->configured_mode;
	active_mode = xpon->active_mode;
	active_mode_valid = xpon->active_mode_valid;
	mutex_unlock(&xpon->state_lock);
	mutex_unlock(&zx_xpon_instances_lock);

	reply = genlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!reply)
		return -ENOMEM;
	header = genlmsg_put_reply(reply, info, &zx_xpon_genl_family, 0,
				   AIROHA_XPON_CMD_GET_LINE);
	if (!header) {
		nlmsg_free(reply);
		return -EMSGSIZE;
	}
	ret = nla_put_u32(reply, AIROHA_XPON_ATTR_IFINDEX, ifindex) ?:
	      nla_put_u8(reply, AIROHA_XPON_ATTR_MODE, configured_mode);
	if (!ret && active_mode_valid)
		ret = nla_put_u8(reply, AIROHA_XPON_ATTR_ACTIVE_MODE,
				 active_mode);
	if (ret) {
		nlmsg_free(reply);
		return ret;
	}
	genlmsg_end(reply, header);
	return genlmsg_reply(reply, info);
}

static int zx_xpon_genl_set_line(struct sk_buff *skb, struct genl_info *info)
{
	struct zx_xpon *xpon;
	enum airoha_xpon_mode mode;
	u32 ifindex;
	int ret;

	if (!info->attrs[AIROHA_XPON_ATTR_IFINDEX] ||
	    !info->attrs[AIROHA_XPON_ATTR_MODE])
		return -EINVAL;
	ifindex = nla_get_u32(info->attrs[AIROHA_XPON_ATTR_IFINDEX]);
	mode = nla_get_u8(info->attrs[AIROHA_XPON_ATTR_MODE]);

	mutex_lock(&zx_xpon_instances_lock);
	xpon = zx_xpon_find_locked(genl_info_net(info), ifindex);
	if (!xpon) {
		ret = -ENODEV;
		goto out_unlock;
	}

	rtnl_lock();
	mutex_lock(&xpon->state_lock);
	ret = zx_xpon_set_mode_locked(xpon, mode);
	mutex_unlock(&xpon->state_lock);
	rtnl_unlock();

out_unlock:
	mutex_unlock(&zx_xpon_instances_lock);
	return ret;
}

static int zx_xpon_put_status(struct sk_buff *reply, struct zx_xpon *xpon)
{
	static const char *const mpcp_names[] = {
		"wait", "registering", "register-request",
		"register-pending", "registered", "denied", "unknown"
	};
	struct zx_bosa_diagnostics optics = {};
	struct nlattr *group;
	bool epon;
	int optics_error, ret = -EMSGSIZE;

	optics_error = zx_bosa_get_diagnostics(xpon->bosa, &optics);
	mutex_lock(&xpon->state_lock);
	epon = zx_xpon_mode_is_epon(xpon->active_mode_valid ?
					    xpon->active_mode :
					    xpon->configured_mode);

	group = nla_nest_start(reply, AIROHA_XPON_ATTR_LINE);
	if (!group)
		goto out;
	if (nla_put_string(reply, XPON_LINE_CONFIGURED_MODE,
			   zx_xpon_mode_name(xpon->configured_mode)))
		goto out;
	if (nla_put_string(reply, XPON_LINE_ACTIVE_MODE,
			   xpon->active_mode_valid ?
				   zx_xpon_mode_name(xpon->active_mode) :
				   "none"))
		goto out;
	if (nla_put_u8(reply, XPON_LINE_MODE_PENDING,
		       xpon->active_mode_valid &&
			       xpon->configured_mode != xpon->active_mode))
		goto out;
	if (nla_put_string(reply, XPON_LINE_LIFECYCLE,
			   zx_xpon_lifecycle_name(xpon->lifecycle)))
		goto out;
	if (nla_put_s32(reply, XPON_LINE_LAST_START_ERROR,
			xpon->last_start_error))
		goto out;
	if (nla_put_u8(reply, XPON_LINE_OPTICAL_SIGNAL, xpon->optical_signal))
		goto out;
	if (nla_put_u8(reply, XPON_LINE_RX_ACTIVE, xpon->rx_active))
		goto out;
	if (!epon && nla_put_u8(reply, XPON_LINE_PHY_READY, xpon->phy_ready))
		goto out;
	if (nla_put_string(reply, XPON_LINE_XGTC_SYNC,
			   epon ? "not-applicable" :
			   xpon->xgtc_sync ? "in-sync" :
			   xpon->onu_state == ZX_XGPON_O6 ? "re-sync" : "hunt"))
		goto out;
	if (epon && nla_put_u8(reply, XPON_LINE_PCS_SYNC, 0))
		goto out;
	if (nla_put_u8(reply, XPON_LINE_PCS_PROFILE_VALID,
		       xpon->pcs_profile_valid))
		goto out;
	if (xpon->pcs_profile_valid &&
	    nla_put_string(reply, XPON_LINE_PCS_PROFILE,
			   zx_xpon_mode_name(xpon->active_mode)))
		goto out;
	nla_nest_end(reply, group);

	group = nla_nest_start(reply, AIROHA_XPON_ATTR_FRONTEND);
	if (!group)
		goto out;
	if (nla_put_s32(reply, XPON_FRONTEND_ERROR, optics_error))
		goto out;
	if (nla_put_string(reply, XPON_FRONTEND_CALIBRATION,
			   calibration_name(optics.calibration)))
		goto out;
	if (!optics_error &&
	    nla_put_u8(reply, XPON_FRONTEND_TX_GATE_ENABLED,
		       optics.tx_gate_enabled))
		goto out;
	if (!optics_error && (optics.valid & ZX_BOSA_DIAG_TEMP) &&
	    nla_put_s32(reply, XPON_FRONTEND_TEMPERATURE_8472,
			optics.temperature))
		goto out;
	if (!optics_error && (optics.valid & ZX_BOSA_DIAG_VOLT) &&
	    nla_put_u32(reply, XPON_FRONTEND_VOLTAGE_8472, optics.voltage))
		goto out;
	if (!optics_error && (optics.valid & ZX_BOSA_DIAG_TX_BIAS) &&
	    nla_put_u32(reply, XPON_FRONTEND_TX_BIAS_8472, optics.tx_bias))
		goto out;
	if (!optics_error && (optics.valid & ZX_BOSA_DIAG_TX_POWER) &&
	    nla_put_u32(reply, XPON_FRONTEND_TX_POWER_8472, optics.tx_power))
		goto out;
	if (!optics_error && (optics.valid & ZX_BOSA_DIAG_RX_POWER) &&
	    nla_put_u32(reply, XPON_FRONTEND_RX_POWER_8472, optics.rx_power))
		goto out;
	nla_nest_end(reply, group);

	group = nla_nest_start(reply, AIROHA_XPON_ATTR_REGISTRATION);
	if (!group)
		goto out;
	if (nla_put_string(reply, XPON_REGISTRATION_ONU_STATE,
			   epon ? "not-applicable" :
				  zx_xgpon_onu_state_name(xpon->onu_state)))
		goto out;
	if (nla_put_u8(reply, XPON_REGISTRATION_ONU_ID_VALID,
		       xpon->onu_id_valid))
		goto out;
	if (!epon && xpon->onu_id_valid &&
	    nla_put_u32(reply, XPON_REGISTRATION_ONU_ID, xpon->onu_id))
		goto out;
	if (nla_put_string(reply, XPON_REGISTRATION_MPCP_STATE,
			   epon ? mpcp_names[min_t(unsigned int,
						   xpon->epon.mpcp_state,
						   ARRAY_SIZE(mpcp_names) - 1)] :
				  "not-applicable"))
		goto out;
	if (epon && nla_put_u8(reply, XPON_REGISTRATION_LLID_VALID, 0))
		goto out;
	if (nla_put_u8(reply, XPON_REGISTRATION_UPSTREAM_TX_ARMED,
		       xpon->tx_armed))
		goto out;
	if (nla_put_u8(reply, XPON_REGISTRATION_SERIAL_CONFIGURED,
		       xpon->identity.active_identity.serial_configured))
		goto out;
	if (nla_put_u8(reply, XPON_REGISTRATION_REGISTRATION_ID_CONFIGURED,
		       xpon->identity.active_identity.registration_id_configured))
		goto out;
	nla_nest_end(reply, group);

	group = nla_nest_start(reply, AIROHA_XPON_ATTR_DATAPATH);
	if (!group)
		goto out;
	if (nla_put_u8(reply, XPON_DATAPATH_DATA_PATH_CONFIGURED,
		       xpon->data_path.configured))
		goto out;
	if (nla_put_u8(reply, XPON_DATAPATH_SERVICE_READY,
		       xpon->service_ready))
		goto out;
	nla_nest_end(reply, group);

	group = nla_nest_start(reply, AIROHA_XPON_ATTR_COUNTERS);
	if (!group)
		goto out;
	if (nla_put_u32(reply, XPON_COUNTERS_RX_START_COUNT,
			xpon->stats.rx_start_count))
		goto out;
	if (!epon &&
	    (nla_put_u64_64bit(reply, XPON_COUNTERS_XGTC_RX,
			       xpon->stats.xgtc_rx, XPON_COUNTERS_UNSPEC) ||
	     nla_put_u64_64bit(reply, XPON_COUNTERS_UPSTREAM_BURSTS_TX,
			       xpon->stats.upstream_bursts_tx,
			       XPON_COUNTERS_UNSPEC) ||
	     nla_put_u64_64bit(reply, XPON_COUNTERS_PLOAMD_RX,
			       xpon->stats.ploamd_rx, XPON_COUNTERS_UNSPEC) ||
	     nla_put_u64_64bit(reply, XPON_COUNTERS_PLOAMU_TX,
			       xpon->stats.ploamu_tx, XPON_COUNTERS_UNSPEC) ||
	     nla_put_u64_64bit(reply, XPON_COUNTERS_XGEM_RX,
			       xpon->stats.xgem_rx, XPON_COUNTERS_UNSPEC) ||
	     nla_put_u64_64bit(reply, XPON_COUNTERS_XGEM_TX,
			       xpon->stats.xgem_tx, XPON_COUNTERS_UNSPEC)))
		goto out;
	if (epon &&
	    (nla_put_u32(reply, XPON_COUNTERS_DISCOVERY_GATES, 0) ||
	     nla_put_u32(reply, XPON_COUNTERS_REGISTER_REQUESTS, 0) ||
	     nla_put_u32(reply, XPON_COUNTERS_REGISTER_MESSAGES, 0) ||
	     nla_put_u32(reply, XPON_COUNTERS_REGISTER_ACKS, 0) ||
	     nla_put_u32(reply, XPON_COUNTERS_REGISTER_NACKS, 0) ||
	     nla_put_u32(reply, XPON_COUNTERS_MPCP_TIMEOUTS, 0) ||
	     nla_put_u32(reply, XPON_COUNTERS_MAC_ERRORS, 0)))
		goto out;
	if (nla_put_u32(reply, XPON_COUNTERS_SYNC_LOSSES,
			xpon->stats.phy_lof_count) ||
	    nla_put_u32(reply, XPON_COUNTERS_RECOVERIES,
			xpon->stats.recovery_count) ||
	    nla_put_u32(reply, XPON_COUNTERS_FULL_REINITIALIZATIONS,
			xpon->stats.full_reinit_count))
		goto out;
	nla_nest_end(reply, group);

	ret = 0;
out:
	mutex_unlock(&xpon->state_lock);
	return ret;
}

static int zx_xpon_genl_get_status(struct sk_buff *skb, struct genl_info *info)
{
	struct zx_xpon *xpon;
	struct sk_buff *reply;
	void *header;
	int ret;

	if (!info->attrs[AIROHA_XPON_ATTR_IFINDEX])
		return -EINVAL;
	reply = genlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!reply)
		return -ENOMEM;
	header = genlmsg_put_reply(reply, info, &zx_xpon_genl_family, 0,
				   AIROHA_XPON_CMD_GET_STATUS);
	if (!header) {
		nlmsg_free(reply);
		return -EMSGSIZE;
	}
	mutex_lock(&zx_xpon_instances_lock);
	xpon = zx_xpon_find_locked(genl_info_net(info),
				   nla_get_u32(info->attrs[AIROHA_XPON_ATTR_IFINDEX]));
	ret = xpon ? zx_xpon_put_status(reply, xpon) : -ENODEV;
	mutex_unlock(&zx_xpon_instances_lock);
	if (ret) {
		nlmsg_free(reply);
		return ret;
	}
	genlmsg_end(reply, header);
	return genlmsg_reply(reply, info);
}

static const struct nla_policy zx_xpon_genl_policy[AIROHA_XPON_ATTR_MAX + 1] = {
	[AIROHA_XPON_ATTR_IFINDEX] = { .type = NLA_U32 },
	[AIROHA_XPON_ATTR_MODE] = NLA_POLICY_RANGE(
		NLA_U8, AIROHA_XPON_MODE_GPON, AIROHA_XPON_MODE_EPON_10G_10G),
	[AIROHA_XPON_ATTR_ACTIVE_MODE] = { .type = NLA_U8 },
};

static const struct genl_small_ops zx_xpon_genl_ops[] = {
	{
		.cmd = AIROHA_XPON_CMD_GET_STATUS,
		.doit = zx_xpon_genl_get_status,
	},
	{
		.cmd = AIROHA_XPON_CMD_GET_LINE,
		.doit = zx_xpon_genl_get_line,
	},
	{
		.cmd = AIROHA_XPON_CMD_SET_LINE,
		.flags = GENL_ADMIN_PERM,
		.doit = zx_xpon_genl_set_line,
	},
};

static struct genl_family zx_xpon_genl_family = {
	.name = AIROHA_XPON_GENL_NAME,
	.version = AIROHA_XPON_GENL_VERSION,
	.maxattr = AIROHA_XPON_ATTR_MAX,
	.policy = zx_xpon_genl_policy,
	.netnsok = true,
	.module = THIS_MODULE,
	.small_ops = zx_xpon_genl_ops,
	.n_small_ops = ARRAY_SIZE(zx_xpon_genl_ops),
};

int zx_xpon_netlink_init(void)
{
	return genl_register_family(&zx_xpon_genl_family);
}

void zx_xpon_netlink_exit(void)
{
	genl_unregister_family(&zx_xpon_genl_family);
}

void zx_xpon_netlink_register(struct zx_xpon *xpon)
{
	mutex_lock(&zx_xpon_instances_lock);
	list_add_tail(&xpon->netlink_node, &zx_xpon_instances);
	mutex_unlock(&zx_xpon_instances_lock);
}

void zx_xpon_netlink_unregister(struct zx_xpon *xpon)
{
	mutex_lock(&zx_xpon_instances_lock);
	list_del_init(&xpon->netlink_node);
	mutex_unlock(&zx_xpon_instances_lock);
}
