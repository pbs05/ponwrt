/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ZX279132_XPON_PRIVATE_H_
#define _ZX279132_XPON_PRIVATE_H_

#include <linux/atomic.h>
#include <linux/debugfs.h>
#include <linux/device.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/spinlock.h>
#include <linux/types.h>
#include <linux/workqueue.h>

#include "zx279132-xpon-netlink.h"

#define ZX_XPON_MAX_DATA_PATHS		64
#define ZX_XPON_MAX_TCONTS		8
#define ZX_PON_VID_ANY			0xffff

enum zx_xpon_lifecycle {
	ZX_XPON_STOPPED,
	ZX_XPON_WAIT_OPTICAL_SIGNAL,
	ZX_XPON_PMA_CONFIGURED,
	ZX_XPON_WAIT_LINE_SYNC,
	ZX_XPON_PROTOCOL_ACTIVATING,
	ZX_XPON_OPERATIONAL,
	ZX_XPON_ERROR,
};

/* Matches ZTE XMAC 0x16500[4:0] hardware ONU state encoding */
enum zx_xgpon_onu_state {
	ZX_XGPON_O1 = 1,
	ZX_XGPON_O2_3 = 3,
	ZX_XGPON_O4 = 4,
	ZX_XGPON_O5 = 5,
	ZX_XGPON_O6 = 6,
	ZX_XGPON_O7 = 7,
};

enum zx_epon_mpcp_state {
	ZX_EPON_MPCP_WAIT,
	ZX_EPON_MPCP_REGISTERING,
	ZX_EPON_MPCP_REGISTER_REQUEST,
	ZX_EPON_MPCP_REGISTER_PENDING,
	ZX_EPON_MPCP_REGISTERED,
	ZX_EPON_MPCP_DENIED,
};

enum zx_bosa_cal_state {
	ZX_BOSA_CAL_UNKNOWN,
	ZX_BOSA_CAL_READY,
	ZX_BOSA_CAL_MISSING,
	ZX_BOSA_CAL_INVALID,
	ZX_BOSA_CAL_NOT_REQUIRED,
};

struct zx_bosa_signal_status {
	u8 a2_status;
	int gpio_los_raw;
	int gpio_tx_power;
	int gpio_ben;
	bool signal_present;
	bool signal_valid;
};

struct zx_bosa_diagnostics {
	u32 valid;
	s16 temperature;
	u16 voltage;
	u16 tx_bias;
	u16 tx_power;
	u16 rx_power;
	u8 status_6e;
	u8 raw_ddm[10];
	enum zx_bosa_cal_state calibration;
	bool tx_gate_enabled;
	char vendor_name[17];
	char vendor_pn[17];
	char vendor_rev[5];
	u8 dmt;
};

#define ZX_BOSA_DIAG_TEMP	BIT(0)
#define ZX_BOSA_DIAG_VOLT	BIT(1)
#define ZX_BOSA_DIAG_TX_BIAS	BIT(2)
#define ZX_BOSA_DIAG_TX_POWER	BIT(3)
#define ZX_BOSA_DIAG_RX_POWER	BIT(4)

struct zx_bosa;

struct zx_xpon_identity {
	bool serial_configured;
	u8 serial_number[8];
	const char *serial_source;
	bool registration_id_configured;
	u8 registration_id[36];
};

struct zx_xpon_data_path_entry {
	u16 alloc_id;
	u16 gem_id;
	u16 vlan_id;
	u8 pbit_mask;
	bool multicast;
	u8 tcont_idx;
};

struct zx_xpon_data_path {
	spinlock_t lock;
	bool configured;
	unsigned int count;
	unsigned int pending_count;
	struct zx_xpon_data_path_entry entries[ZX_XPON_MAX_DATA_PATHS];
	struct zx_xpon_data_path_entry pending_entries[ZX_XPON_MAX_DATA_PATHS];
};

struct zx_xpon_tcont {
	bool active;
	u16 alloc_id;
};

struct zx_xpon_crypto_keys {
	spinlock_t lock;
	u8 pon_tag[8];
	bool pon_tag_valid;
	u8 default_ploam_ik[16];
	u8 msk[16];
	u8 sk[16];
	u8 omci_ik[16];
	u8 ploam_ik[16];
	u8 kek[16];
	u8 unicast_key[2][16];
	u8 active_key_idx;
	bool msk_override;
	bool keys_derived;
};

struct zx_xpon_leds;

struct zx_xpon {
	struct device *dev;
	struct list_head netlink_node;
	struct mutex state_lock;
	spinlock_t hw_lock;

	struct zx_bosa *bosa;
	struct net_device *pon_netdev;
	struct net_device *omci_netdev;
	struct net_device *oam_netdev;
	struct zx_xpon_leds *leds;
	struct dentry *debugfs_dir;

	void __iomem *sys_ctrl;
	void __iomem *top_crm;
	void __iomem *pin_mux;
	void __iomem *ncs_pll;
	void __iomem *pon_serdes;
	void __iomem *pon_serdes_pll;
	void __iomem *pon_base;
	void __iomem *efuse;
	int pon_irq;

	struct delayed_work poll_work;
	bool removing;
	bool hw_initialized;
	bool pp_registered;
	bool irq_masked_fallback;
	bool is_zx279133;

	enum airoha_xpon_mode configured_mode;
	enum airoha_xpon_mode active_mode;
	bool active_mode_valid;

	enum zx_xpon_lifecycle lifecycle;
	int last_start_error;
	bool optical_signal;
	bool phy_ready;
	bool xgtc_sync;
	bool rx_active;
	bool pcs_profile_valid;

	enum zx_xgpon_onu_state onu_state;
	u16 onu_id;
	bool onu_id_valid;
	u16 omcc_gem_id;
	u32 eqd;
	u32 random_delay;
	u8 profile_mask;
	struct {
		bool valid;
		u8 fec;
		u32 ctrl;
		u32 pream0;
		u32 pream1;
		u32 delim0;
		u32 delim1;
	} burst_profiles[4];
	bool tx_armed;
	bool service_ready;
	unsigned long state_deadline_jiffies;

	struct zx_xpon_tcont tconts[ZX_XPON_MAX_TCONTS];
	struct zx_xpon_crypto_keys keys;

	struct {
		enum zx_epon_mpcp_state mpcp_state;
		bool llid_valid;
		u16 llid;
	} epon;

	struct {
		struct zx_xpon_identity default_identity;
		struct zx_xpon_identity pending_identity;
		struct zx_xpon_identity active_identity;
	} identity;

	struct zx_xpon_data_path data_path;

	struct {
		u32 rx_start_count;
		u32 phy_lof_count;
		u32 recovery_count;
		u32 full_reinit_count;
		u64 ploamd_rx;
		u64 ploamu_tx;
		u64 sn_grants;
		u64 rng_grants;
		u64 upstream_bursts_tx;
		u64 xgtc_rx;
		u64 xgem_rx;
		u64 xgem_tx;
		u64 omci_rx;
		u64 omci_tx;
		u64 omci_mic_err;
		u64 ploam_mic_err;
		u64 utxc_err;
		u8 last_ploamd[48];
		u8 last_ploamu[48];
	} stats;
};

static inline bool zx_xpon_mode_is_epon(enum airoha_xpon_mode mode)
{
	return mode == AIROHA_XPON_MODE_EPON_1G ||
	       mode == AIROHA_XPON_MODE_EPON_10G_1G ||
	       mode == AIROHA_XPON_MODE_EPON_10G_10G;
}

const char *zx_xpon_mode_name(enum airoha_xpon_mode mode);
int zx_xpon_set_mode_locked(struct zx_xpon *xpon, enum airoha_xpon_mode mode);
void zx_xpon_sync_laser_locked(struct zx_xpon *xpon);

/* Hardware / MAC layer (zx279132-xpon-mac.c) */
u32 zx_xmac_read(struct zx_xpon *xpon, u32 idx);
void zx_xmac_write(struct zx_xpon *xpon, u32 idx, u32 val);
u32 zx_gmac_read(struct zx_xpon *xpon, u32 idx);
void zx_gmac_write(struct zx_xpon *xpon, u32 idx, u32 val);
bool zx_xpon_hw_serdes_rx_ready(struct zx_xpon *xpon);
bool zx_xpon_hw_mac_los(struct zx_xpon *xpon);
bool zx_xpon_hw_xgtc_synced(struct zx_xpon *xpon);
int zx_xpon_hw_start_locked(struct zx_xpon *xpon);
void zx_xpon_hw_stop_locked(struct zx_xpon *xpon);
void zx_xpon_hw_set_sn(struct zx_xpon *xpon, const u8 sn[8]);
void zx_xpon_hw_set_reg_id(struct zx_xpon *xpon, const u8 reg_id[36]);
void zx_xpon_hw_set_onu_state(struct zx_xpon *xpon,
			      enum zx_xgpon_onu_state state, u16 onu_id);
void zx_xpon_hw_set_sn_alloc_enable(struct zx_xpon *xpon, bool enable);
void zx_xpon_hw_set_upstream_enable(struct zx_xpon *xpon, bool enable);
void zx_xpon_hw_set_downstream_enable(struct zx_xpon *xpon, bool enable);
void zx_xpon_hw_set_default_profiles(struct zx_xpon *xpon);
int zx_xpon_hw_set_profile(struct zx_xpon *xpon, const u8 msg[48]);
void zx_xpon_hw_set_upstream_speed_para(struct zx_xpon *xpon);
u32 zx_xpon_hw_set_random_delay(struct zx_xpon *xpon);
void zx_xpon_hw_set_eqd(struct zx_xpon *xpon, u32 eqd_val, u8 eqd_flag);
void zx_xpon_hw_write_sn_mic(struct zx_xpon *xpon, const u8 mic[8]);
void zx_xpon_hw_write_reg_mic(struct zx_xpon *xpon, const u8 mic[8]);
void zx_xpon_hw_write_ack_mic(struct zx_xpon *xpon, const u8 mic[8]);
void zx_xpon_hw_write_unicast_key(struct zx_xpon *xpon, const u8 key[16],
				  u8 key_idx);
void zx_xpon_hw_write_ugemt_key(struct zx_xpon *xpon, const u8 key[16],
				u8 key_idx);
void zx_xpon_hw_clear_ugemt_key(struct zx_xpon *xpon);
int zx_xpon_hw_create_omcc(struct zx_xpon *xpon, u16 onu_id);
int zx_xpon_hw_tcont_alloc(struct zx_xpon *xpon, u16 alloc_id);
int zx_xpon_hw_tcont_find(struct zx_xpon *xpon, u16 alloc_id);
void zx_xpon_hw_tcont_remove(struct zx_xpon *xpon, u16 alloc_id);
void zx_xpon_hw_tcont_clear_all(struct zx_xpon *xpon);
int zx_xpon_hw_gem_enable_ds(struct zx_xpon *xpon, u16 gem_id, bool multicast);
int zx_xpon_hw_gem_disable_ds(struct zx_xpon *xpon, u16 gem_id);
void zx_xpon_hw_gem_set_us_aes(struct zx_xpon *xpon, u16 gem_id, bool enable);
void zx_xpon_data_path_on_epoch_reset_locked(struct zx_xpon *xpon);
void zx_xpon_data_path_reconcile_locked(struct zx_xpon *xpon);
void zx_xpon_update_service_carrier_locked(struct zx_xpon *xpon);
int zx_xpon_hw_send_ploam(struct zx_xpon *xpon, const u8 msg[48]);
int zx_xpon_hw_read_ploam(struct zx_xpon *xpon, u8 msg[48]);
void zx_xpon_hw_poll_counters_locked(struct zx_xpon *xpon);
irqreturn_t zx_xpon_irq_thread(int irq, void *data);

/* PLOAM / Crypto / Activation state machine (zx279132-xpon-ploam.c) */
void zx_xpon_keys_init(struct zx_xpon *xpon);
void zx_xpon_keys_reset(struct zx_xpon *xpon);
void zx_xpon_keys_derive_from_regid(struct zx_xpon *xpon, const u8 pon_tag[8]);
void zx_xpon_keys_derive_from_msk(struct zx_xpon *xpon, const u8 msk[16]);
void zx_xpon_ploam_mic_calc(const u8 key[16], u8 dir, const u8 msg40[40],
			    u8 mic8[8]);
int zx_xpon_omci_mic_append(struct zx_xpon *xpon, u8 *pdu, unsigned int body_len);
bool zx_xpon_omci_mic_verify(struct zx_xpon *xpon, const u8 *pdu,
			     unsigned int total_len);
void zx_xpon_ploam_reset_locked(struct zx_xpon *xpon);
void zx_xpon_ploam_on_sn_configured_locked(struct zx_xpon *xpon);
void zx_xpon_ploam_on_sync_change_locked(struct zx_xpon *xpon, bool synced);
void zx_xpon_ploam_handle_rx_locked(struct zx_xpon *xpon, const u8 msg[48]);
void zx_xpon_ploam_tick_locked(struct zx_xpon *xpon);

/* BOSA frontend driver helpers */
int zx_bosa_driver_register(void);
void zx_bosa_driver_unregister(void);
struct zx_bosa *zx_bosa_get(struct device *consumer, const char *phandle_name);
void zx_bosa_put(struct zx_bosa *bosa);
struct device *zx_bosa_device(struct zx_bosa *bosa);
int zx_bosa_get_diagnostics(struct zx_bosa *bosa,
			    struct zx_bosa_diagnostics *diag);
int zx_bosa_get_signal_status(struct zx_bosa *bosa,
			      struct zx_bosa_signal_status *status);
int zx_bosa_set_tx_enable(struct zx_bosa *bosa, bool enable);

/* Generic Netlink interface */
int zx_xpon_netlink_init(void);
void zx_xpon_netlink_exit(void);
void zx_xpon_netlink_register(struct zx_xpon *xpon);
void zx_xpon_netlink_unregister(struct zx_xpon *xpon);

/* LED triggers */
struct zx_xpon_leds *zx_xpon_leds_create(struct device *dev,
					 const char *pon_name);
void zx_xpon_leds_destroy(void *data);
void zx_xpon_leds_update(struct zx_xpon *xpon);

#endif /* _ZX279132_XPON_PRIVATE_H_ */
