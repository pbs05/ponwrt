// SPDX-License-Identifier: GPL-2.0-only
/*
 * ZTE ZX279132 xPON controller framework (Stage 1: optics, sysfs, netlink, netdevs)
 */

#include <linux/ctype.h>
#include <linux/debugfs.h>
#include <linux/etherdevice.h>
#include <linux/hex.h>
#include <linux/if_arp.h>
#include <linux/if_vlan.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/rtnetlink.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/unaligned.h>
#include <linux/zx279132_pon_np.h>

#include "zx279132-xpon-private.h"

#define ZX_XPON_POLL_IDLE_MS	1000
#define ZX_XPON_POLL_FAST_MS	250
#define ZX_OMCI_MAX_PDU_LEN	1980
#define ZX_OMCI_HEADER_LEN	10
#define ZX_OAM_MAX_PDU_LEN	1500

struct zx_xpon_pon_priv {
	struct zx_xpon *xpon;
};

struct zx_xpon_ctrl_priv {
	struct zx_xpon *xpon;
	struct net_device *pon_netdev;
};

static const char *const zx_xpon_mode_names[] = {
	[AIROHA_XPON_MODE_GPON] = "gpon",
	[AIROHA_XPON_MODE_XGPON] = "xgpon",
	[AIROHA_XPON_MODE_XGSPON] = "xgspon",
	[AIROHA_XPON_MODE_EPON_1G] = "epon-1g",
	[AIROHA_XPON_MODE_EPON_10G_1G] = "epon-10g-1g",
	[AIROHA_XPON_MODE_EPON_10G_10G] = "epon-10g-10g",
};

const char *zx_xpon_mode_name(enum airoha_xpon_mode mode)
{
	if (mode < ARRAY_SIZE(zx_xpon_mode_names) && zx_xpon_mode_names[mode])
		return zx_xpon_mode_names[mode];
	return "unknown";
}

int zx_xpon_set_mode_locked(struct zx_xpon *xpon, enum airoha_xpon_mode mode)
{
	if (mode < AIROHA_XPON_MODE_GPON || mode > AIROHA_XPON_MODE_EPON_10G_10G)
		return -EINVAL;
	if (mode == xpon->configured_mode)
		return 0;

	xpon->configured_mode = mode;
	if (netif_running(xpon->pon_netdev) ||
	    xpon->lifecycle != ZX_XPON_STOPPED) {
		dev_info(xpon->dev,
			 "PON line mode %s will take effect on next interface activation\n",
			 zx_xpon_mode_name(mode));
		return 0;
	}

	dev_info(xpon->dev, "PON line mode set to %s\n", zx_xpon_mode_name(mode));
	return 0;
}

static size_t trimmed_len(const char *buf, size_t count)
{
	while (count && isspace(buf[count - 1]))
		count--;
	return count;
}

/* Sysfs attributes matching airoha-xpon ABI */
static ssize_t serial_number_show(struct device *dev,
				  struct device_attribute *attr, char *buf)
{
	struct zx_xpon *xpon = dev_get_drvdata(dev);
	struct zx_xpon_identity pending;

	mutex_lock(&xpon->state_lock);
	pending = xpon->identity.pending_identity;
	mutex_unlock(&xpon->state_lock);

	if (!pending.serial_configured)
		return sysfs_emit(buf, "none\n");
	return sysfs_emit(buf, "%*phN\n", 8, pending.serial_number);
}

static ssize_t serial_number_store(struct device *dev,
				   struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct zx_xpon *xpon = dev_get_drvdata(dev);
	struct zx_xpon_identity next;
	char value[17];
	size_t len = trimmed_len(buf, count);

	mutex_lock(&xpon->state_lock);
	next = xpon->identity.pending_identity;
	if (sysfs_streq(buf, "default")) {
		next.serial_configured =
			xpon->identity.default_identity.serial_configured;
		next.serial_source =
			xpon->identity.default_identity.serial_source;
		memcpy(next.serial_number,
		       xpon->identity.default_identity.serial_number,
		       sizeof(next.serial_number));
	} else if (sysfs_streq(buf, "none")) {
		memset(next.serial_number, 0, sizeof(next.serial_number));
		next.serial_configured = false;
		next.serial_source = "none";
	} else {
		if (len != 16) {
			mutex_unlock(&xpon->state_lock);
			return -EINVAL;
		}
		memcpy(value, buf, len);
		value[len] = '\0';
		if (hex2bin(next.serial_number, value,
			    sizeof(next.serial_number))) {
			mutex_unlock(&xpon->state_lock);
			return -EINVAL;
		}
		next.serial_configured = true;
		next.serial_source = "sysfs-override";
	}
	xpon->identity.pending_identity = next;
	if (xpon->hw_initialized && xpon->onu_state <= ZX_XGPON_O2_3) {
		xpon->identity.active_identity.serial_configured =
			next.serial_configured;
		xpon->identity.active_identity.serial_source =
			next.serial_source;
		memcpy(xpon->identity.active_identity.serial_number,
		       next.serial_number, sizeof(next.serial_number));
		if (next.serial_configured) {
			zx_xpon_hw_set_sn(xpon, next.serial_number);
			if (xpon->onu_state == ZX_XGPON_O2_3) {
				zx_xpon_hw_set_sn_alloc_enable(xpon, true);
				if (xpon->pcs_profile_valid) {
					zx_xpon_ploam_on_sn_configured_locked(xpon);
					zx_xpon_sync_laser_locked(xpon);
				}
			}
		} else {
			zx_xpon_hw_set_sn_alloc_enable(xpon, false);
		}
	}
	mutex_unlock(&xpon->state_lock);
	return count;
}
static DEVICE_ATTR(serial_number, 0600, serial_number_show, serial_number_store);

static ssize_t registration_id_show(struct device *dev,
				    struct device_attribute *attr, char *buf)
{
	struct zx_xpon *xpon = dev_get_drvdata(dev);
	struct zx_xpon_identity pending;

	mutex_lock(&xpon->state_lock);
	pending = xpon->identity.pending_identity;
	mutex_unlock(&xpon->state_lock);

	if (!pending.registration_id_configured)
		return sysfs_emit(buf, "default-zero\n");
	return sysfs_emit(buf, "%*phN\n", 36, pending.registration_id);
}

static ssize_t registration_id_store(struct device *dev,
				     struct device_attribute *attr,
				     const char *buf, size_t count)
{
	struct zx_xpon *xpon = dev_get_drvdata(dev);
	struct zx_xpon_identity next;
	char value[73];
	size_t len = trimmed_len(buf, count);

	mutex_lock(&xpon->state_lock);
	next = xpon->identity.pending_identity;
	if (sysfs_streq(buf, "default")) {
		next.registration_id_configured =
			xpon->identity.default_identity.registration_id_configured;
		memcpy(next.registration_id,
		       xpon->identity.default_identity.registration_id,
		       sizeof(next.registration_id));
	} else if (sysfs_streq(buf, "none")) {
		memset(next.registration_id, 0, sizeof(next.registration_id));
		next.registration_id_configured = false;
	} else {
		if (len != 72) {
			mutex_unlock(&xpon->state_lock);
			return -EINVAL;
		}
		memcpy(value, buf, len);
		value[len] = '\0';
		if (hex2bin(next.registration_id, value,
			    sizeof(next.registration_id))) {
			mutex_unlock(&xpon->state_lock);
			return -EINVAL;
		}
		next.registration_id_configured = true;
	}
	xpon->identity.pending_identity = next;
	if (xpon->hw_initialized && xpon->onu_state < ZX_XGPON_O5) {
		xpon->identity.active_identity.registration_id_configured =
			next.registration_id_configured;
		memcpy(xpon->identity.active_identity.registration_id,
		       next.registration_id, sizeof(next.registration_id));
		zx_xpon_hw_set_reg_id(xpon, next.registration_id);
		if (xpon->keys.pon_tag_valid)
			zx_xpon_keys_derive_from_regid(xpon, xpon->keys.pon_tag);
	}
	mutex_unlock(&xpon->state_lock);
	return count;
}
static DEVICE_ATTR(registration_id, 0600, registration_id_show,
		   registration_id_store);

static ssize_t active_serial_number_show(struct device *dev,
					 struct device_attribute *attr,
					 char *buf)
{
	struct zx_xpon *xpon = dev_get_drvdata(dev);
	struct zx_xpon_identity active;

	mutex_lock(&xpon->state_lock);
	active = xpon->identity.active_identity;
	mutex_unlock(&xpon->state_lock);

	if (!active.serial_configured)
		return sysfs_emit(buf, "none\n");
	return sysfs_emit(buf, "%*phN\n", 8, active.serial_number);
}
static DEVICE_ATTR_RO(active_serial_number);

static bool zx_xpon_gem_active_in_list(const struct zx_xpon_data_path_entry *list,
				       unsigned int n, u16 gem_id)
{
	unsigned int i;

	for (i = 0; i < n; i++) {
		if (list[i].gem_id == gem_id)
			return true;
	}
	return false;
}

static void zx_xpon_data_path_clear_hw_locked(struct zx_xpon *xpon)
{
	unsigned long flags;
	unsigned int i;

	if (xpon->hw_initialized) {
		for (i = 0; i < xpon->data_path.count; i++) {
			if (!xpon->data_path.entries[i].multicast)
				zx_xpon_hw_gem_set_us_aes(xpon,
							  xpon->data_path.entries[i].gem_id,
							  false);
			zx_xpon_hw_gem_disable_ds(xpon,
						  xpon->data_path.entries[i].gem_id);
		}
	}

	spin_lock_irqsave(&xpon->data_path.lock, flags);
	xpon->data_path.configured = false;
	xpon->data_path.count = 0;
	spin_unlock_irqrestore(&xpon->data_path.lock, flags);
	zx279132_eth_pon_offload_flush();
}

void zx_xpon_update_service_carrier_locked(struct zx_xpon *xpon)
{
	bool ready;

	if (!xpon->pon_netdev)
		return;

	ready = netif_running(xpon->pon_netdev) &&
		xpon->hw_initialized &&
		xpon->onu_state == ZX_XGPON_O5 &&
		xpon->data_path.configured &&
		xpon->service_ready;

	if (ready) {
		netif_carrier_on(xpon->pon_netdev);
		netif_tx_wake_all_queues(xpon->pon_netdev);
	} else {
		zx279132_eth_pon_offload_flush();
		netif_tx_stop_all_queues(xpon->pon_netdev);
		netif_carrier_off(xpon->pon_netdev);
	}
}

void zx_xpon_data_path_on_epoch_reset_locked(struct zx_xpon *xpon)
{
	unsigned long flags;

	zx_xpon_data_path_clear_hw_locked(xpon);
	spin_lock_irqsave(&xpon->data_path.lock, flags);
	xpon->data_path.pending_count = 0;
	spin_unlock_irqrestore(&xpon->data_path.lock, flags);
	zx_xpon_update_service_carrier_locked(xpon);
}

static int zx_xpon_apply_data_path_entries_locked(
	struct zx_xpon *xpon, struct zx_xpon_data_path_entry *next,
	unsigned int n)
{
	unsigned long flags;
	unsigned int i;

	for (i = 0; i < n; i++) {
		int slot;

		if (next[i].multicast) {
			next[i].tcont_idx = 0;
			continue;
		}
		slot = zx_xpon_hw_tcont_find(xpon, next[i].alloc_id);
		if (slot < 0)
			return -EAGAIN;
		next[i].tcont_idx = (u8)slot;
	}

	for (i = 0; i < xpon->data_path.count; i++) {
		u16 old_gem = xpon->data_path.entries[i].gem_id;

		if (!zx_xpon_gem_active_in_list(next, n, old_gem)) {
			zx_xpon_hw_gem_set_us_aes(xpon, old_gem, false);
			zx_xpon_hw_gem_disable_ds(xpon, old_gem);
		}
	}

	for (i = 0; i < n; i++) {
		if (!next[i].multicast)
			zx_xpon_hw_gem_set_us_aes(xpon, next[i].gem_id, false);
		zx_xpon_hw_gem_enable_ds(xpon, next[i].gem_id,
					 next[i].multicast);
	}

	spin_lock_irqsave(&xpon->data_path.lock, flags);
	memcpy(xpon->data_path.entries, next, sizeof(next[0]) * n);
	xpon->data_path.count = n;
	xpon->data_path.pending_count = 0;
	xpon->data_path.configured = true;
	spin_unlock_irqrestore(&xpon->data_path.lock, flags);

	zx279132_eth_pon_offload_flush();
	zx_xpon_update_service_carrier_locked(xpon);
	return 0;
}

void zx_xpon_data_path_reconcile_locked(struct zx_xpon *xpon)
{
	struct zx_xpon_data_path_entry next[ZX_XPON_MAX_DATA_PATHS];
	unsigned int n;

	if (!xpon->data_path.pending_count)
		return;

	n = min_t(unsigned int, xpon->data_path.pending_count,
		  ZX_XPON_MAX_DATA_PATHS);
	memcpy(next, xpon->data_path.pending_entries, sizeof(next[0]) * n);
	zx_xpon_apply_data_path_entries_locked(xpon, next, n);
}

static ssize_t omci_msk_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t count)
{
	struct zx_xpon *xpon = dev_get_drvdata(dev);
	size_t len = trimmed_len(buf, count);
	u8 key[16];
	char value[33];

	if (len != 32)
		return -EINVAL;
	memcpy(value, buf, len);
	value[len] = '\0';
	if (hex2bin(key, value, sizeof(key)))
		return -EINVAL;

	mutex_lock(&xpon->state_lock);
	if (!xpon->hw_initialized) {
		mutex_unlock(&xpon->state_lock);
		memzero_explicit(key, sizeof(key));
		return -ENOLINK;
	}
	zx_xpon_keys_derive_from_msk(xpon, key);
	mutex_unlock(&xpon->state_lock);

	memzero_explicit(key, sizeof(key));
	return count;
}
static DEVICE_ATTR_WO(omci_msk);

static ssize_t data_path_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct zx_xpon *xpon = dev_get_drvdata(dev);
	ssize_t len;
	unsigned int i;

	mutex_lock(&xpon->state_lock);
	len = sysfs_emit(buf, "configured=%d count=%u pending=%u",
			 xpon->data_path.configured, xpon->data_path.count,
			 xpon->data_path.pending_count);
	for (i = 0; i < xpon->data_path.count; i++) {
		const struct zx_xpon_data_path_entry *p =
			&xpon->data_path.entries[i];

		len += sysfs_emit_at(buf, len, " path=%u:%u:%u:%02x:%u",
				     p->alloc_id, p->gem_id, p->vlan_id,
				     p->pbit_mask, p->multicast);
	}
	mutex_unlock(&xpon->state_lock);
	return len + sysfs_emit_at(buf, len, "\n");
}

static int zx_parse_data_path_token(const char *tok,
				    struct zx_xpon_data_path_entry *out)
{
	unsigned int alloc_id, gem_id, vlan_id, pbit_mask, mcast = 0;
	int n;

	n = sscanf(tok, "%u:%u:%u:%x:%u", &alloc_id, &gem_id, &vlan_id,
		   &pbit_mask, &mcast);
	if (n < 4)
		return -EINVAL;
	if (mcast > 1 ||
	    (!mcast && alloc_id > 0x3fff) ||
	    (mcast && alloc_id != 0xffff) ||
	    gem_id > 0xffff ||
	    (vlan_id > 4094 && vlan_id != ZX_PON_VID_ANY) ||
	    !pbit_mask || pbit_mask > 0xff)
		return -EINVAL;

	out->alloc_id = (u16)alloc_id;
	out->gem_id = (u16)gem_id;
	out->vlan_id = (u16)vlan_id;
	out->pbit_mask = (u8)pbit_mask;
	out->multicast = mcast != 0;
	out->tcont_idx = 0;
	return 0;
}

static ssize_t data_path_store(struct device *dev,
			       struct device_attribute *attr, const char *buf,
			       size_t count)
{
	struct zx_xpon *xpon = dev_get_drvdata(dev);
	struct zx_xpon_data_path_entry *parsed;
	char *kbuf, *p, *tok;
	unsigned int n = 0;
	int ret;

	if (sysfs_streq(buf, "clear")) {
		mutex_lock(&xpon->state_lock);
		zx_xpon_data_path_on_epoch_reset_locked(xpon);
		zx_xpon_leds_update(xpon);
		mutex_unlock(&xpon->state_lock);
		return count;
	}

	kbuf = kstrndup(buf, count, GFP_KERNEL);
	if (!kbuf)
		return -ENOMEM;

	parsed = kcalloc(ZX_XPON_MAX_DATA_PATHS, sizeof(*parsed), GFP_KERNEL);
	if (!parsed) {
		kfree(kbuf);
		return -ENOMEM;
	}

	p = kbuf;
	tok = strsep(&p, " \t\r\n");
	if (!tok || strcmp(tok, "replace") != 0) {
		ret = -EINVAL;
		goto out_free;
	}

	while ((tok = strsep(&p, " \t\r\n")) != NULL) {
		if (!*tok)
			continue;
		if (n >= ZX_XPON_MAX_DATA_PATHS) {
			ret = -E2BIG;
			goto out_free;
		}
		ret = zx_parse_data_path_token(tok, &parsed[n]);
		if (ret)
			goto out_free;
		n++;
	}

	if (!n) {
		ret = -EINVAL;
		goto out_free;
	}

	mutex_lock(&xpon->state_lock);
	if (!xpon->hw_initialized || xpon->onu_state != ZX_XGPON_O5) {
		ret = -ENOLINK;
		goto out_unlock;
	}

	ret = zx_xpon_apply_data_path_entries_locked(xpon, parsed, n);
	if (ret == -EAGAIN) {
		unsigned long flags;

		zx_xpon_data_path_clear_hw_locked(xpon);
		spin_lock_irqsave(&xpon->data_path.lock, flags);
		memcpy(xpon->data_path.pending_entries, parsed,
		       sizeof(parsed[0]) * n);
		xpon->data_path.pending_count = n;
		spin_unlock_irqrestore(&xpon->data_path.lock, flags);
		zx_xpon_update_service_carrier_locked(xpon);
		zx_xpon_leds_update(xpon);
	} else if (!ret) {
		zx_xpon_leds_update(xpon);
	}

out_unlock:
	mutex_unlock(&xpon->state_lock);
out_free:
	kfree(parsed);
	kfree(kbuf);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(data_path);

static ssize_t service_ready_show(struct device *dev,
				  struct device_attribute *attr, char *buf)
{
	struct zx_xpon *xpon = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", READ_ONCE(xpon->service_ready));
}

static ssize_t service_ready_store(struct device *dev,
				   struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct zx_xpon *xpon = dev_get_drvdata(dev);
	bool ready;
	int ret;

	ret = kstrtobool(buf, &ready);
	if (ret)
		return ret;

	mutex_lock(&xpon->state_lock);
	xpon->service_ready = ready;
	zx_xpon_update_service_carrier_locked(xpon);
	zx_xpon_leds_update(xpon);
	mutex_unlock(&xpon->state_lock);
	return count;
}
static DEVICE_ATTR_RW(service_ready);

static struct attribute *zx_xpon_attrs[] = {
	&dev_attr_serial_number.attr,
	&dev_attr_active_serial_number.attr,
	&dev_attr_registration_id.attr,
	&dev_attr_omci_msk.attr,
	&dev_attr_data_path.attr,
	&dev_attr_service_ready.attr,
	NULL,
};

static const struct attribute_group zx_xpon_group = {
	.attrs = zx_xpon_attrs,
};

static const struct attribute_group *zx_xpon_groups[] = {
	&zx_xpon_group,
	NULL,
};

void zx_xpon_sync_laser_locked(struct zx_xpon *xpon)
{
	bool want_tx = xpon->pon_netdev &&
		       netif_running(xpon->pon_netdev) &&
		       xpon->hw_initialized &&
		       xpon->optical_signal &&
		       xpon->tx_armed &&
		       xpon->onu_state != ZX_XGPON_O7;

	zx_bosa_set_tx_enable(xpon->bosa, want_tx);
}

static void zx_xpon_update_lifecycle_locked(struct zx_xpon *xpon)
{
	if (!xpon->pon_netdev || !netif_running(xpon->pon_netdev)) {
		xpon->lifecycle = ZX_XPON_STOPPED;
	} else if (xpon->last_start_error || xpon->onu_state == ZX_XGPON_O7) {
		xpon->lifecycle = ZX_XPON_ERROR;
	} else if (!xpon->optical_signal) {
		xpon->lifecycle = ZX_XPON_WAIT_OPTICAL_SIGNAL;
	} else if (!xpon->hw_initialized) {
		xpon->lifecycle = ZX_XPON_PMA_CONFIGURED;
	} else if (!xpon->xgtc_sync && xpon->onu_state != ZX_XGPON_O6) {
		xpon->lifecycle = ZX_XPON_WAIT_LINE_SYNC;
	} else if (xpon->onu_state == ZX_XGPON_O5) {
		xpon->lifecycle = ZX_XPON_OPERATIONAL;
	} else {
		xpon->lifecycle = ZX_XPON_PROTOCOL_ACTIVATING;
	}
}

/* Optical and XG-PON state poller */
static void zx_xpon_poll_work(struct work_struct *work)
{
	struct zx_xpon *xpon = container_of(work, struct zx_xpon, poll_work.work);
	struct zx_bosa_signal_status sig = {};
	unsigned long next_delay = msecs_to_jiffies(ZX_XPON_POLL_IDLE_MS);
	u8 msg[48];
	bool running, synced;
	int ret, budget = 16;

	ret = zx_bosa_get_signal_status(xpon->bosa, &sig);

	mutex_lock(&xpon->state_lock);
	if (xpon->removing) {
		mutex_unlock(&xpon->state_lock);
		return;
	}

	if (!ret && sig.signal_valid)
		xpon->optical_signal = sig.signal_present;
	else
		xpon->optical_signal = false;

	running = xpon->pon_netdev && netif_running(xpon->pon_netdev);
	if (!running) {
		if (xpon->hw_initialized) {
			zx_xpon_hw_stop_locked(xpon);
			zx_xpon_ploam_reset_locked(xpon);
		}
	} else if (!xpon->optical_signal) {
		if (xpon->hw_initialized) {
			xpon->phy_ready = false;
			xpon->rx_active = false;
			if (xpon->xgtc_sync) {
				xpon->xgtc_sync = false;
				zx_xpon_ploam_on_sync_change_locked(xpon, false);
			}
			zx_xpon_ploam_tick_locked(xpon);
		}
		next_delay = msecs_to_jiffies(ZX_XPON_POLL_FAST_MS);
	} else {
		if (!xpon->hw_initialized) {
			xpon->last_start_error = zx_xpon_hw_start_locked(xpon);
			if (xpon->last_start_error)
				dev_err(xpon->dev,
					"failed to start PON MAC: %d\n",
					xpon->last_start_error);
		}

		if (xpon->hw_initialized) {
			xpon->phy_ready = zx_xpon_hw_serdes_rx_ready(xpon);
			xpon->rx_active = xpon->phy_ready &&
					  !zx_xpon_hw_mac_los(xpon);
			synced = zx_xpon_hw_xgtc_synced(xpon);

			if (synced != xpon->xgtc_sync ||
			    (synced && xpon->onu_state == ZX_XGPON_O1)) {
				xpon->xgtc_sync = synced;
				zx_xpon_ploam_on_sync_change_locked(xpon,
								    synced);
			}

			while (budget-- > 0 &&
			       zx_xpon_hw_read_ploam(xpon, msg) == 0)
				zx_xpon_ploam_handle_rx_locked(xpon, msg);

			zx_xpon_ploam_tick_locked(xpon);
			zx_xpon_hw_poll_counters_locked(xpon);

			if (xpon->onu_state != ZX_XGPON_O5 ||
			    xpon->irq_masked_fallback)
				next_delay = msecs_to_jiffies(ZX_XPON_POLL_FAST_MS);
		}
	}

	zx_xpon_update_lifecycle_locked(xpon);
	zx_xpon_sync_laser_locked(xpon);
	zx_xpon_leds_update(xpon);
	mutex_unlock(&xpon->state_lock);

	schedule_delayed_work(&xpon->poll_work, next_delay);
}

/* PON data netdev (pon0) */
static int zx_pon_open(struct net_device *netdev)
{
	struct zx_xpon_pon_priv *priv = netdev_priv(netdev);
	struct zx_xpon *xpon = priv->xpon;

	mutex_lock(&xpon->state_lock);
	if (xpon->hw_initialized)
		zx_xpon_hw_stop_locked(xpon);
	zx_xpon_ploam_reset_locked(xpon);

	xpon->active_mode = xpon->configured_mode;
	xpon->active_mode_valid = true;
	xpon->last_start_error = 0;
	xpon->identity.active_identity = xpon->identity.pending_identity;
	xpon->epon.mpcp_state = ZX_EPON_MPCP_WAIT;

	if (xpon->optical_signal)
		xpon->last_start_error = zx_xpon_hw_start_locked(xpon);

	zx_xpon_update_lifecycle_locked(xpon);
	zx_xpon_sync_laser_locked(xpon);
	zx_xpon_leds_update(xpon);
	mutex_unlock(&xpon->state_lock);

	netif_carrier_off(netdev);
	netif_tx_stop_all_queues(netdev);
	mod_delayed_work(system_wq, &xpon->poll_work, 0);
	return 0;
}

static int zx_pon_stop(struct net_device *netdev)
{
	struct zx_xpon_pon_priv *priv = netdev_priv(netdev);
	struct zx_xpon *xpon = priv->xpon;

	zx279132_eth_pon_offload_flush();
	netif_tx_stop_all_queues(netdev);
	netif_carrier_off(netdev);
	if (xpon->omci_netdev)
		netif_carrier_off(xpon->omci_netdev);

	mutex_lock(&xpon->state_lock);
	if (xpon->hw_initialized)
		zx_xpon_hw_stop_locked(xpon);
	zx_xpon_ploam_reset_locked(xpon);
	xpon->active_mode_valid = false;
	xpon->service_ready = false;
	xpon->last_start_error = 0;
	zx_xpon_update_lifecycle_locked(xpon);
	zx_xpon_sync_laser_locked(xpon);
	zx_xpon_leds_update(xpon);
	mutex_unlock(&xpon->state_lock);

	return 0;
}

static bool zx_pon_lookup_tx_path(struct zx_xpon *xpon, u16 vid, u8 pbit,
				  u8 *tcont_idx, u16 *gem_id)
{
	unsigned long flags;
	const struct zx_xpon_data_path_entry *best = NULL;
	unsigned int i;
	int best_score = 0;

	spin_lock_irqsave(&xpon->data_path.lock, flags);
	if (!xpon->data_path.configured || !xpon->data_path.count) {
		spin_unlock_irqrestore(&xpon->data_path.lock, flags);
		return false;
	}

	for (i = 0; i < xpon->data_path.count; i++) {
		const struct zx_xpon_data_path_entry *e =
			&xpon->data_path.entries[i];
		int score = 0;

		if (e->multicast)
			continue;
		if (e->vlan_id == vid && (e->pbit_mask & BIT(pbit)))
			score = 4;
		else if (e->vlan_id == ZX_PON_VID_ANY &&
			 (e->pbit_mask & BIT(pbit)))
			score = 3;
		else if (e->vlan_id == vid)
			score = 2;
		else if (e->vlan_id == ZX_PON_VID_ANY)
			score = 1;
		else if (!best)
			score = 1;

		if (score > best_score) {
			best = e;
			best_score = score;
		}
	}

	if (best) {
		*tcont_idx = best->tcont_idx;
		*gem_id = best->gem_id;
	}
	spin_unlock_irqrestore(&xpon->data_path.lock, flags);
	return best != NULL;
}

static netdev_tx_t zx_pon_xmit(struct sk_buff *skb, struct net_device *netdev)
{
	struct zx_xpon_pon_priv *priv = netdev_priv(netdev);
	struct zx_xpon *xpon = priv->xpon;
	u16 vid = ZX_PON_VID_ANY, gem_id = 0;
	u8 pbit = 0, tcont_idx = 0;
	bool vlan_inserted = false;
	bool unicast;
	unsigned int orig_len;
	int ret;

	if (READ_ONCE(xpon->onu_state) != ZX_XGPON_O5 ||
	    !READ_ONCE(xpon->service_ready)) {
		netdev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	if (skb_vlan_tag_present(skb)) {
		skb = vlan_insert_tag_set_proto(skb, skb->vlan_proto,
						skb_vlan_tag_get(skb));
		if (!skb) {
			netdev->stats.tx_dropped++;
			return NETDEV_TX_OK;
		}
		vlan_inserted = true;
	}

	if (pskb_may_pull(skb, VLAN_ETH_HLEN)) {
		__be16 proto = get_unaligned((__be16 *)(skb->data + 12));

		if (proto == htons(ETH_P_8021Q) ||
		    proto == htons(ETH_P_8021AD)) {
			u16 tci = get_unaligned_be16(skb->data + 14);

			vid = tci & VLAN_VID_MASK;
			pbit = (tci >> 13) & 0x7U;
		}
	}

	if (!zx_pon_lookup_tx_path(xpon, vid, pbit, &tcont_idx, &gem_id)) {
		netdev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	orig_len = skb->len;
	unicast = !is_multicast_ether_addr(skb->data);
	ret = zx279132_eth_pon_xmit_data(skb, tcont_idx, pbit, gem_id, unicast,
					 netdev_xmit_more());
	if (ret == -EBUSY) {
		if (vlan_inserted) {
			netdev->stats.tx_dropped++;
			dev_kfree_skb_any(skb);
			return NETDEV_TX_OK;
		}
		return NETDEV_TX_BUSY;
	}
	if (ret) {
		netdev->stats.tx_dropped++;
		return NETDEV_TX_OK;
	}

	netdev->stats.tx_packets++;
	netdev->stats.tx_bytes += orig_len;
	xpon->stats.xgem_tx++;
	return NETDEV_TX_OK;
}

static const struct net_device_ops zx_pon_netdev_ops = {
	.ndo_open = zx_pon_open,
	.ndo_stop = zx_pon_stop,
	.ndo_start_xmit = zx_pon_xmit,
	.ndo_set_mac_address = eth_mac_addr,
	.ndo_validate_addr = eth_validate_addr,
	.ndo_setup_tc = zx279132_eth_pon_setup_tc,
};

/* Control netdevs (omci0 / oam0) */
static int zx_ctrl_iflink(const struct net_device *netdev)
{
	const struct zx_xpon_ctrl_priv *priv = netdev_priv(netdev);

	return READ_ONCE(priv->pon_netdev->ifindex);
}

static int zx_ctrl_open(struct net_device *netdev)
{
	struct zx_xpon_ctrl_priv *priv = netdev_priv(netdev);

	netif_start_queue(netdev);
	if (priv->xpon && netdev == priv->xpon->omci_netdev &&
	    READ_ONCE(priv->xpon->onu_state) == ZX_XGPON_O5)
		netif_carrier_on(netdev);
	else
		netif_carrier_off(netdev);
	return 0;
}

static int zx_ctrl_stop(struct net_device *netdev)
{
	netif_tx_disable(netdev);
	netif_carrier_off(netdev);
	return 0;
}

static netdev_tx_t zx_ctrl_xmit(struct sk_buff *skb, struct net_device *netdev)
{
	struct zx_xpon_ctrl_priv *priv = netdev_priv(netdev);
	struct zx_xpon *xpon = priv->xpon;
	unsigned int body_len, send_len;
	u16 omcc_gem;
	u8 *buf;
	int ret;

	if (!xpon || netdev != xpon->omci_netdev ||
	    READ_ONCE(xpon->onu_state) != ZX_XGPON_O5 ||
	    !READ_ONCE(xpon->onu_id_valid)) {
		netdev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	if (skb->len < ZX_OMCI_HEADER_LEN || skb->len > ZX_OMCI_MAX_PDU_LEN + 4) {
		netdev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	buf = kmalloc(ZX_OMCI_MAX_PDU_LEN + 4, GFP_ATOMIC);
	if (!buf) {
		netdev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	skb_copy_bits(skb, 0, buf, skb->len);
	if (buf[3] == 0x0a) {
		if (skb->len != 44 && skb->len != 48) {
			kfree(buf);
			netdev->stats.tx_dropped++;
			dev_kfree_skb_any(skb);
			return NETDEV_TX_OK;
		}
		body_len = 44;
	} else if (buf[3] == 0x0b) {
		u16 decl = get_unaligned_be16(buf + 8);

		body_len = 10U + decl;
		if (body_len > ZX_OMCI_MAX_PDU_LEN ||
		    (skb->len != body_len && skb->len != body_len + 4)) {
			kfree(buf);
			netdev->stats.tx_dropped++;
			dev_kfree_skb_any(skb);
			return NETDEV_TX_OK;
		}
	} else {
		kfree(buf);
		netdev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	ret = zx_xpon_omci_mic_append(xpon, buf, body_len);
	if (ret) {
		kfree(buf);
		netdev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	send_len = body_len + 4;
	omcc_gem = READ_ONCE(xpon->omcc_gem_id);
	ret = zx279132_eth_pon_xmit_omci(buf, send_len, omcc_gem);
	kfree(buf);
	if (ret) {
		netdev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}

	netdev->stats.tx_packets++;
	netdev->stats.tx_bytes += skb->len;
	xpon->stats.omci_tx++;
	dev_kfree_skb_any(skb);
	return NETDEV_TX_OK;
}

static void zx_xpon_pp_rx_omci(void *priv, const u8 *data, unsigned int len,
			       u16 gem_id)
{
	struct zx_xpon *xpon = priv;
	struct net_device *ndev = READ_ONCE(xpon->omci_netdev);
	struct sk_buff *skb;

	if (!ndev || !netif_running(ndev) ||
	    READ_ONCE(xpon->onu_state) != ZX_XGPON_O5)
		return;

	if (!zx_xpon_omci_mic_verify(xpon, data, len)) {
		xpon->stats.omci_mic_err++;
		ndev->stats.rx_errors++;
		return;
	}

	skb = netdev_alloc_skb(ndev, len + 2);
	if (!skb) {
		ndev->stats.rx_dropped++;
		return;
	}

	skb_reserve(skb, 2);
	skb_put_data(skb, data, len);
	skb_reset_mac_header(skb);
	skb->pkt_type = PACKET_HOST;
	skb->protocol = htons(0);
	ndev->stats.rx_packets++;
	ndev->stats.rx_bytes += len;
	xpon->stats.omci_rx++;
	netif_rx(skb);
}

static void zx_xpon_pp_rx_data(void *priv, struct napi_struct *napi,
			       const u8 *data, unsigned int len,
			       int src_port, u32 w0, u32 w1, u32 w2, u32 w3)
{
	struct zx_xpon *xpon = priv;
	struct net_device *ndev = READ_ONCE(xpon->pon_netdev);
	struct sk_buff *skb;

	if (!ndev || !netif_running(ndev) ||
	    READ_ONCE(xpon->onu_state) != ZX_XGPON_O5 ||
	    !READ_ONCE(xpon->data_path.configured) ||
	    !READ_ONCE(xpon->service_ready)) {
		if (ndev)
			ndev->stats.rx_dropped++;
		return;
	}

	skb = netdev_alloc_skb_ip_align(ndev, len);
	if (!skb) {
		ndev->stats.rx_dropped++;
		return;
	}

	skb_put_data(skb, data, len);
	skb->protocol = eth_type_trans(skb, ndev);
	ndev->stats.rx_packets++;
	ndev->stats.rx_bytes += len;
	xpon->stats.xgem_rx++;
	if (napi)
		napi_gro_receive(napi, skb);
	else
		netif_receive_skb(skb);
}

static void zx_xpon_pp_set_tx_queue(void *priv, bool stop)
{
	struct zx_xpon *xpon = priv;
	struct net_device *ndev = READ_ONCE(xpon->pon_netdev);

	if (!ndev)
		return;

	if (stop) {
		netif_tx_stop_all_queues(ndev);
	} else if (netif_running(ndev) &&
		   READ_ONCE(xpon->onu_state) == ZX_XGPON_O5 &&
		   READ_ONCE(xpon->data_path.configured) &&
		   READ_ONCE(xpon->service_ready)) {
		netif_tx_wake_all_queues(ndev);
	}
}

static bool zx_xpon_pp_is_pon_netdev(void *priv, const struct net_device *dev)
{
	struct zx_xpon *xpon = priv;

	return dev && READ_ONCE(xpon->pon_netdev) == dev;
}

static bool zx_xpon_pp_lookup_offload_bearer(void *priv, u16 vid, u8 pbit,
					     u8 *tcont_idx, u16 *gem_id)
{
	struct zx_xpon *xpon = priv;

	if (READ_ONCE(xpon->onu_state) != ZX_XGPON_O5 ||
	    !READ_ONCE(xpon->service_ready))
		return false;

	return zx_pon_lookup_tx_path(xpon, vid, pbit, tcont_idx, gem_id);
}

static const struct zx279132_pon_np_ops zx_xpon_pp_ops = {
	.rx_omci = zx_xpon_pp_rx_omci,
	.rx_data = zx_xpon_pp_rx_data,
	.set_tx_queue = zx_xpon_pp_set_tx_queue,
	.is_pon_netdev = zx_xpon_pp_is_pon_netdev,
	.lookup_offload_bearer = zx_xpon_pp_lookup_offload_bearer,
};

static const struct net_device_ops zx_ctrl_netdev_ops = {
	.ndo_open = zx_ctrl_open,
	.ndo_stop = zx_ctrl_stop,
	.ndo_start_xmit = zx_ctrl_xmit,
	.ndo_get_iflink = zx_ctrl_iflink,
};

static void zx_omci_setup(struct net_device *netdev)
{
	netdev->type = ARPHRD_NONE;
	netdev->hard_header_len = 0;
	netdev->addr_len = 0;
	netdev->mtu = ZX_OMCI_MAX_PDU_LEN;
	netdev->min_mtu = ZX_OMCI_HEADER_LEN;
	netdev->max_mtu = ZX_OMCI_MAX_PDU_LEN;
	netdev->tx_queue_len = 32;
	netdev->flags = IFF_POINTOPOINT | IFF_NOARP;
	netdev->netdev_ops = &zx_ctrl_netdev_ops;
	netdev->needs_free_netdev = true;
}

static void zx_oam_setup(struct net_device *netdev)
{
	netdev->type = ARPHRD_NONE;
	netdev->hard_header_len = 0;
	netdev->addr_len = 0;
	netdev->mtu = ZX_OAM_MAX_PDU_LEN;
	netdev->min_mtu = 1;
	netdev->max_mtu = ZX_OAM_MAX_PDU_LEN;
	netdev->tx_queue_len = 32;
	netdev->flags = IFF_POINTOPOINT | IFF_NOARP;
	netdev->netdev_ops = &zx_ctrl_netdev_ops;
	netdev->needs_free_netdev = true;
}

static struct net_device *zx_create_ctrl_netdev(struct zx_xpon *xpon,
						const char *pattern,
						void (*setup)(struct net_device *))
{
	struct net_device *netdev;
	struct zx_xpon_ctrl_priv *priv;
	int ret;

	netdev = alloc_netdev(sizeof(*priv), pattern, NET_NAME_ENUM, setup);
	if (!netdev)
		return ERR_PTR(-ENOMEM);

	priv = netdev_priv(netdev);
	priv->xpon = xpon;
	priv->pon_netdev = xpon->pon_netdev;
	SET_NETDEV_DEV(netdev, xpon->dev);
	dev_net_set(netdev, dev_net(xpon->pon_netdev));
	netif_carrier_off(netdev);

	rtnl_lock();
	ret = register_netdevice(netdev);
	rtnl_unlock();
	if (ret) {
		free_netdev(netdev);
		return ERR_PTR(ret);
	}
	return netdev;
}

/* Debugfs status view */
static int zx_xpon_debugfs_show(struct seq_file *m, void *unused)
{
	struct zx_xpon *xpon = m->private;
	struct zx_bosa_diagnostics diag = {};
	struct zx_bosa_signal_status sig = {};
	int diag_ret, sig_ret;

	diag_ret = zx_bosa_get_diagnostics(xpon->bosa, &diag);
	sig_ret = zx_bosa_get_signal_status(xpon->bosa, &sig);

	mutex_lock(&xpon->state_lock);
	seq_printf(m, "configured_mode: %s\n",
		   zx_xpon_mode_name(xpon->configured_mode));
	seq_printf(m, "active_mode: %s\n",
		   xpon->active_mode_valid ? zx_xpon_mode_name(xpon->active_mode) :
					     "none");
	seq_printf(m, "optical_signal: %d\n", xpon->optical_signal);
	seq_printf(m, "bosa_diag_ret: %d\n", diag_ret);
	if (!diag_ret) {
		seq_printf(m, "bosa_vendor_name: %s\n", diag.vendor_name);
		seq_printf(m, "bosa_vendor_pn: %s\n", diag.vendor_pn);
		seq_printf(m, "bosa_vendor_rev: %s\n", diag.vendor_rev);
		seq_printf(m, "bosa_dmt: 0x%02x\n", diag.dmt);
		seq_printf(m, "bosa_raw_ddm: %*ph\n", 10, diag.raw_ddm);
		seq_printf(m, "bosa_a2_6e: 0x%02x (tx_gate_enabled=%d)\n",
			   diag.status_6e, diag.tx_gate_enabled);
		seq_printf(m, "bosa_temp_raw: %d voltage_raw: %u tx_bias_raw: %u tx_pwr_raw: %u rx_pwr_raw: %u\n",
			   diag.temperature, diag.voltage, diag.tx_bias,
			   diag.tx_power, diag.rx_power);
	}
	seq_printf(m, "bosa_sig_ret: %d\n", sig_ret);
	seq_printf(m, "gpio_rx_los_or_sd: %d gpio_tx_power: %d gpio_ben: %d bosa_cal: %d\n",
		   sig.gpio_los_raw, sig.gpio_tx_power, sig.gpio_ben,
		   diag.calibration);
	seq_printf(m, "hw_initialized: %d irq_fallback: %d phy_ready: %d xgtc_sync: %d rx_active: %d\n",
		   xpon->hw_initialized, xpon->irq_masked_fallback,
		   xpon->phy_ready, xpon->xgtc_sync, xpon->rx_active);
	seq_printf(m, "onu_state: %d onu_id_valid: %d onu_id: %u omcc_gem: %u eqd: %u rnd_delay: %u profile_mask: 0x%02x tx_armed: %d service_ready: %d\n",
		   xpon->onu_state, xpon->onu_id_valid, xpon->onu_id,
		   xpon->omcc_gem_id, xpon->eqd, xpon->random_delay,
		   xpon->profile_mask, xpon->tx_armed, xpon->service_ready);
	seq_printf(m, "ploamd_rx: %llu ploamu_tx: %llu sn_grants: %llu rng_grants: %llu bursts_tx: %llu ploam_mic_err: %llu\n",
		   xpon->stats.ploamd_rx, xpon->stats.ploamu_tx,
		   xpon->stats.sn_grants, xpon->stats.rng_grants,
		   xpon->stats.upstream_bursts_tx, xpon->stats.ploam_mic_err);
	seq_printf(m, "omci_rx: %llu omci_tx: %llu omci_mic_err: %llu xgem_rx: %llu xgem_tx: %llu utxc_err: %llu\n",
		   xpon->stats.omci_rx, xpon->stats.omci_tx,
		   xpon->stats.omci_mic_err, xpon->stats.xgem_rx,
		   xpon->stats.xgem_tx, xpon->stats.utxc_err);
	{
		unsigned int i;

		seq_puts(m, "tconts:");
		for (i = 0; i < ZX_XPON_MAX_TCONTS; i++) {
			if (xpon->tconts[i].active)
				seq_printf(m, " [%u]=%u", i,
					   xpon->tconts[i].alloc_id);
		}
		seq_putc(m, '\n');
	}
	seq_printf(m, "last_ploamd: %*ph\n", 16, xpon->stats.last_ploamd);
	seq_printf(m, "last_ploamu: %*ph\n", 16, xpon->stats.last_ploamu);
	if (xpon->hw_initialized && xpon->pon_serdes && xpon->top_crm &&
	    xpon->pon_base &&
	    (readl(xpon->top_crm + 0x44) & BIT(0)) &&
	    ((readl(xpon->top_crm + 0x48) & 0x1004U) == 0x1004U) &&
	    ((readl(xpon->top_crm + 0x70) & 0x3U) == 0x3U)) {
		u32 pll_20 = (!xpon->is_zx279133 && xpon->pon_serdes_pll) ?
			     readl(xpon->pon_serdes_pll + 0x20) : 0U;

		seq_printf(m, "pll_20: 0x%08x serdes_d0: 0x%08x serdes_e4: 0x%08x topcrm_0c: 0x%08x topcrm_48: 0x%08x topcrm_70: 0x%08x\n",
			   pll_20,
			   readl(xpon->pon_serdes + 0xd0),
			   readl(xpon->pon_serdes + 0xe4),
			   readl(xpon->top_crm + 0x0c),
			   readl(xpon->top_crm + 0x48),
			   readl(xpon->top_crm + 0x70));
		seq_printf(m, "pon_top_18: 0x%08x pon_top_40: 0x%08x pon_top_44: 0x%08x gmac_1005: 0x%08x\n",
			   readl(xpon->pon_base + 0x18),
			   readl(xpon->pon_base + 0x40),
			   readl(xpon->pon_base + 0x44),
			   zx_gmac_read(xpon, 0x1005));
		seq_printf(m, "xmac_06: 0x%08x xmac_08: 0x%08x xmac_16003: 0x%08x xmac_16004: 0x%08x xmac_16105: 0x%08x\n",
			   zx_xmac_read(xpon, 0x6),
			   zx_xmac_read(xpon, 0x8),
			   zx_xmac_read(xpon, 0x16003),
			   zx_xmac_read(xpon, 0x16004),
			   zx_xmac_read(xpon, 0x16105));
		seq_printf(m, "xmac_09: 0x%08x nppt_00: 0x%08x nppt_20004: 0x%08x nppt_rst: 0x%08x\n",
			   zx_xmac_read(xpon, 0x9),
			   zx279132_eth_nppt_read(0x00000),
			   zx279132_eth_nppt_read(0x20004),
			   zx279132_eth_nppt_read(0x2c0004));
		seq_printf(m, "xmac_16500: 0x%08x xmac_16504: 0x%08x xmac_1650a: 0x%08x xmac_1652d: 0x%08x xmac_16600: 0x%08x\n",
			   zx_xmac_read(xpon, 0x16500),
			   zx_xmac_read(xpon, 0x16504),
			   zx_xmac_read(xpon, 0x1650a),
			   zx_xmac_read(xpon, 0x1652d),
			   zx_xmac_read(xpon, 0x16600));
		{
			unsigned long hw_flags;
			u32 gem_sel = xpon->onu_id_valid ? xpon->omcc_gem_id : 0U;
			u32 tx_xgem_cnt, tx_xgem_err, rx_xgem_cnt;
			u32 ugem_tc0[4], ugem_gem[4];

			spin_lock_irqsave(&xpon->hw_lock, hw_flags);
			zx_xmac_write(xpon, 0x50000, 0U);
			zx_xmac_write(xpon, 0x50041, gem_sel);
			udelay(1);
			tx_xgem_cnt = zx_xmac_read(xpon, 0x50042);
			tx_xgem_err = zx_xmac_read(xpon, 0x50043);
			zx_xmac_write(xpon, 0x50000, 0x80U);
			zx_xmac_write(xpon, 0x500c1, gem_sel);
			udelay(1);
			rx_xgem_cnt = zx_xmac_read(xpon, 0x500c2);
			zx_xmac_write(xpon, 0x50000, 0U);
			zx_xmac_write(xpon, 0x1688f, 0U);
			udelay(1);
			ugem_tc0[0] = zx_xmac_read(xpon, 0x16900);
			ugem_tc0[1] = zx_xmac_read(xpon, 0x16901);
			ugem_tc0[2] = zx_xmac_read(xpon, 0x16902);
			ugem_tc0[3] = zx_xmac_read(xpon, 0x16903);
			zx_xmac_write(xpon, 0x16897, gem_sel);
			udelay(1);
			ugem_gem[0] = zx_xmac_read(xpon, 0x16920);
			ugem_gem[1] = zx_xmac_read(xpon, 0x16921);
			ugem_gem[2] = zx_xmac_read(xpon, 0x16922);
			ugem_gem[3] = zx_xmac_read(xpon, 0x16923);
			spin_unlock_irqrestore(&xpon->hw_lock, hw_flags);

			seq_printf(m, "xmac_16535: 0x%08x xmac_1669d: 0x%08x xmac_16668: 0x%08x xmac_16669: 0x%08x xmac_50042: 0x%08x xmac_50043: 0x%08x\n",
				   zx_xmac_read(xpon, 0x16535),
				   zx_xmac_read(xpon, 0x1669d),
				   zx_xmac_read(xpon, 0x16668),
				   zx_xmac_read(xpon, 0x16669),
				   tx_xgem_cnt, tx_xgem_err);
			seq_printf(m, "ugem_tc0: 0x%08x 0x%08x 0x%08x 0x%08x ugem_gem(%u): 0x%08x 0x%08x 0x%08x 0x%08x\n",
				   ugem_tc0[0], ugem_tc0[1],
				   ugem_tc0[2], ugem_tc0[3],
				   gem_sel,
				   ugem_gem[0], ugem_gem[1],
				   ugem_gem[2], ugem_gem[3]);
			seq_printf(m, "xmac_16100: 0x%08x xmac_16407: 0x%08x xmac_1640a: 0x%08x xmac_168b1: 0x%08x xmac_500c2: 0x%08x\n",
				   zx_xmac_read(xpon, 0x16100),
				   zx_xmac_read(xpon, 0x16407),
				   zx_xmac_read(xpon, 0x1640a),
				   zx_xmac_read(xpon, 0x168b1),
				   rx_xgem_cnt);
		}
	}
	mutex_unlock(&xpon->state_lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(zx_xpon_debugfs);

static void zx_xpon_cleanup_netdevs(struct zx_xpon *xpon)
{
	if (xpon->oam_netdev) {
		unregister_netdev(xpon->oam_netdev);
		xpon->oam_netdev = NULL;
	}
	if (xpon->omci_netdev) {
		unregister_netdev(xpon->omci_netdev);
		xpon->omci_netdev = NULL;
	}
	if (xpon->pon_netdev) {
		unregister_netdev(xpon->pon_netdev);
		xpon->pon_netdev = NULL;
	}
}

static void zx_xpon_destroy_links(struct zx_xpon *xpon)
{
	if (xpon->pon_netdev)
		sysfs_remove_link(&xpon->pon_netdev->dev.kobj, "xpon");
	sysfs_remove_link(&xpon->dev->kobj, "frontend");
}

static int zx_xpon_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct zx_xpon *xpon;
	struct zx_xpon_pon_priv *pon_priv;
	struct resource *res;
	struct device *bosa_dev;
	int ret;

	xpon = devm_kzalloc(dev, sizeof(*xpon), GFP_KERNEL);
	if (!xpon)
		return -ENOMEM;

	xpon->dev = dev;
	mutex_init(&xpon->state_lock);
	spin_lock_init(&xpon->hw_lock);
	spin_lock_init(&xpon->data_path.lock);
	zx_xpon_keys_init(xpon);
	INIT_LIST_HEAD(&xpon->netlink_node);
	INIT_DELAYED_WORK(&xpon->poll_work, zx_xpon_poll_work);
	xpon->is_zx279133 = of_device_is_compatible(dev->of_node,
						    "zte,zx279133-pon");
	xpon->configured_mode = AIROHA_XPON_MODE_XGPON;
	xpon->lifecycle = ZX_XPON_STOPPED;
	xpon->onu_state = ZX_XGPON_O1;
	xpon->onu_id = 0x3ff;
	xpon->identity.default_identity.serial_source = "none";
	xpon->identity.pending_identity = xpon->identity.default_identity;

	xpon->bosa = zx_bosa_get(dev, "pon-frontend");
	if (IS_ERR(xpon->bosa))
		return dev_err_probe(dev, PTR_ERR(xpon->bosa),
				     "waiting for PON optical frontend\n");

	/* Map hardware windows non-exclusively (shared with topcrm / eth0) */
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "sys_ctrl");
	if (res)
		xpon->sys_ctrl = devm_ioremap(dev, res->start,
					      resource_size(res));
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "top_crm");
	if (res)
		xpon->top_crm = devm_ioremap(dev, res->start,
					     resource_size(res));
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "pin_mux");
	if (res)
		xpon->pin_mux = devm_ioremap(dev, res->start,
					     resource_size(res));
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "ncs_pll");
	if (res)
		xpon->ncs_pll = devm_ioremap(dev, res->start,
					     resource_size(res));
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "pon_serdes");
	if (res)
		xpon->pon_serdes = devm_ioremap(dev, res->start,
						resource_size(res));
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM,
					   "pon_serdes_pll");
	if (res)
		xpon->pon_serdes_pll = devm_ioremap(dev, res->start,
						    resource_size(res));
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "pon_base");
	if (res)
		xpon->pon_base = devm_ioremap(dev, res->start,
					      resource_size(res));
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "efuse");
	if (res)
		xpon->efuse = devm_ioremap(dev, res->start, resource_size(res));
	xpon->pon_irq = platform_get_irq_optional(pdev, 0);
	if (xpon->pon_base)
		writel(0xffffffffU, xpon->pon_base + 0x44);
	if (xpon->pon_irq > 0) {
		ret = devm_request_threaded_irq(dev, xpon->pon_irq, NULL,
						zx_xpon_irq_thread,
						IRQF_ONESHOT,
						"zx279133-xpon", xpon);
		if (ret) {
			dev_err(dev, "failed to request PON IRQ %d: %d\n",
				xpon->pon_irq, ret);
			goto err_put_bosa;
		}
	}

	xpon->pon_netdev = alloc_etherdev(sizeof(*pon_priv));
	if (!xpon->pon_netdev) {
		ret = -ENOMEM;
		goto err_put_bosa;
	}
	pon_priv = netdev_priv(xpon->pon_netdev);
	pon_priv->xpon = xpon;
	strscpy(xpon->pon_netdev->name, "pon%d", IFNAMSIZ);
	xpon->pon_netdev->netdev_ops = &zx_pon_netdev_ops;
	xpon->pon_netdev->features |= NETIF_F_HW_TC;
	xpon->pon_netdev->hw_features |= NETIF_F_HW_TC;
	xpon->pon_netdev->needs_free_netdev = true;
	xpon->pon_netdev->max_mtu = 2000;
	eth_hw_addr_random(xpon->pon_netdev);
	SET_NETDEV_DEV(xpon->pon_netdev, dev);
	netif_carrier_off(xpon->pon_netdev);

	ret = register_netdev(xpon->pon_netdev);
	if (ret) {
		free_netdev(xpon->pon_netdev);
		xpon->pon_netdev = NULL;
		goto err_put_bosa;
	}

	xpon->omci_netdev = zx_create_ctrl_netdev(xpon, "omci%d",
						  zx_omci_setup);
	if (IS_ERR(xpon->omci_netdev)) {
		ret = PTR_ERR(xpon->omci_netdev);
		xpon->omci_netdev = NULL;
		goto err_netdevs;
	}

	xpon->oam_netdev = zx_create_ctrl_netdev(xpon, "oam%d", zx_oam_setup);
	if (IS_ERR(xpon->oam_netdev)) {
		ret = PTR_ERR(xpon->oam_netdev);
		xpon->oam_netdev = NULL;
		goto err_netdevs;
	}

	platform_set_drvdata(pdev, xpon);

	bosa_dev = zx_bosa_device(xpon->bosa);
	ret = sysfs_create_link(&xpon->pon_netdev->dev.kobj, &dev->kobj, "xpon");
	if (ret)
		goto err_netdevs;
	ret = sysfs_create_link(&dev->kobj, &bosa_dev->kobj, "frontend");
	if (ret) {
		sysfs_remove_link(&xpon->pon_netdev->dev.kobj, "xpon");
		goto err_netdevs;
	}

	xpon->leds = zx_xpon_leds_create(dev, xpon->pon_netdev->name);
	if (xpon->leds) {
		ret = devm_add_action_or_reset(dev, zx_xpon_leds_destroy,
					       xpon->leds);
		if (ret)
			xpon->leds = NULL;
	}

	xpon->debugfs_dir = debugfs_create_dir("zx279133-xpon", NULL);
	if (!IS_ERR_OR_NULL(xpon->debugfs_dir))
		debugfs_create_file("status", 0444, xpon->debugfs_dir, xpon,
				    &zx_xpon_debugfs_fops);

	ret = zx279132_eth_pon_register(&zx_xpon_pp_ops, xpon);
	if (ret)
		dev_warn(dev, "eth PON PP ops register returned %d\n", ret);
	else
		xpon->pp_registered = true;

	zx_xpon_netlink_register(xpon);
	schedule_delayed_work(&xpon->poll_work, 0);

	dev_info(dev, "ZX279133 xPON framework ready (%s, %s, %s; mode=%s)\n",
		 xpon->pon_netdev->name, xpon->omci_netdev->name,
		 xpon->oam_netdev->name,
		 zx_xpon_mode_name(xpon->configured_mode));
	return 0;

err_netdevs:
	zx_xpon_cleanup_netdevs(xpon);
err_put_bosa:
	zx_bosa_put(xpon->bosa);
	return ret;
}

static void zx_xpon_remove(struct platform_device *pdev)
{
	struct zx_xpon *xpon = platform_get_drvdata(pdev);

	mutex_lock(&xpon->state_lock);
	xpon->removing = true;
	if (xpon->hw_initialized)
		zx_xpon_hw_stop_locked(xpon);
	xpon->tx_armed = false;
	zx_xpon_sync_laser_locked(xpon);
	mutex_unlock(&xpon->state_lock);

	cancel_delayed_work_sync(&xpon->poll_work);
	zx279132_eth_pon_offload_flush();
	if (xpon->pp_registered) {
		zx279132_eth_pon_unregister(xpon);
		xpon->pp_registered = false;
	}
	zx_xpon_netlink_unregister(xpon);
	debugfs_remove_recursive(xpon->debugfs_dir);
	zx_xpon_destroy_links(xpon);
	zx_xpon_cleanup_netdevs(xpon);
	zx_bosa_put(xpon->bosa);
}

static const struct of_device_id zx_xpon_of_match[] = {
	{ .compatible = "zte,zx279133-pon" },
	{ .compatible = "zte,zx279132-pon" },
	{}
};
MODULE_DEVICE_TABLE(of, zx_xpon_of_match);

static struct platform_driver zx_xpon_driver = {
	.probe = zx_xpon_probe,
	.remove = zx_xpon_remove,
	.driver = {
		.name = "zx279133-xpon",
		.of_match_table = zx_xpon_of_match,
		.dev_groups = zx_xpon_groups,
	},
};

static int __init zx_xpon_init(void)
{
	int ret;

	ret = zx_xpon_netlink_init();
	if (ret)
		return ret;

	ret = zx_bosa_driver_register();
	if (ret) {
		zx_xpon_netlink_exit();
		return ret;
	}

	ret = platform_driver_register(&zx_xpon_driver);
	if (ret) {
		zx_bosa_driver_unregister();
		zx_xpon_netlink_exit();
		return ret;
	}

	return 0;
}

static void __exit zx_xpon_exit(void)
{
	platform_driver_unregister(&zx_xpon_driver);
	zx_bosa_driver_unregister();
	zx_xpon_netlink_exit();
}

module_init(zx_xpon_init);
module_exit(zx_xpon_exit);

MODULE_DESCRIPTION("ZTE ZX279132 xPON MAC and optical frontend framework");
MODULE_LICENSE("GPL");
