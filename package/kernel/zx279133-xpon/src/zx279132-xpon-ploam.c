// SPDX-License-Identifier: GPL-2.0-only
/*
 * ZTE ZX279132 ITU-T G.987.3 / G.9807.1 PLOAM state machine and AES-CMAC engine
 */

#include <crypto/aes.h>
#include <linux/jiffies.h>
#include <linux/random.h>
#include <linux/string.h>
#include <linux/unaligned.h>

#include "zx279132-xpon-private.h"

/* ITU-T G.987.3 Downstream PLOAM message types */
#define PLOAMD_BURST_PROFILE		0x01
#define PLOAMD_ASSIGN_ONU_ID		0x03
#define PLOAMD_RANGING_TIME		0x04
#define PLOAMD_DEACTIVATE_ONU_ID	0x05
#define PLOAMD_DISABLE_SERIAL_NUMBER	0x06
#define PLOAMD_REQUEST_REGISTRATION	0x09
#define PLOAMD_ASSIGN_ALLOC_ID		0x0a
#define PLOAMD_KEY_CONTROL		0x0d
#define PLOAMD_SLEEP_ALLOW		0x12
#define PLOAMD_CALIBRATION_REQUEST	0x13
#define PLOAMD_ADJUST_TX_WAVELENGTH	0x14

/* ITU-T G.987.3 Upstream PLOAM message types */
#define PLOAMU_SERIAL_NUMBER_ONU	0x01
#define PLOAMU_REGISTRATION		0x02
#define PLOAMU_KEY_REPORT		0x05
#define PLOAMU_ACKNOWLEDGE		0x09
#define PLOAMU_SLEEP_REQUEST		0x10

#define ZX_TO1_TIMEOUT_MS		10000
#define ZX_TO2_TIMEOUT_MS		100

static void aes_cmac_shift_left(u8 out[16], const u8 in[16])
{
	int i;
	u8 carry = 0;

	for (i = 15; i >= 0; i--) {
		u8 next = (in[i] & 0x80) ? 1 : 0;

		out[i] = (in[i] << 1) | carry;
		carry = next;
	}
}

/*
 * RFC 4493 AES-128-CMAC (atomic-safe, stack-only via libcrypto aes_encrypt)
 */
static void zx_aes128_cmac(const u8 key[16], const u8 *msg, size_t len,
			   u8 mac[16])
{
	struct crypto_aes_ctx ctx;
	u8 zero[16] = {};
	u8 l[16], k1[16], k2[16], x[16] = {}, y[16], last[16];
	size_t n, i, j;
	bool complete;

	if (aes_expandkey(&ctx, key, 16)) {
		memset(mac, 0, 16);
		return;
	}

	aes_encrypt(&ctx, l, zero);
	aes_cmac_shift_left(k1, l);
	if (l[0] & 0x80)
		k1[15] ^= 0x87;

	aes_cmac_shift_left(k2, k1);
	if (k1[0] & 0x80)
		k2[15] ^= 0x87;

	n = (len + 15) / 16;
	if (n == 0) {
		n = 1;
		complete = false;
	} else {
		complete = (len % 16) == 0;
	}

	if (complete) {
		const u8 *blk = msg + (n - 1) * 16;

		for (j = 0; j < 16; j++)
			last[j] = blk[j] ^ k1[j];
	} else {
		size_t rem = len % 16;
		const u8 *blk = msg + (n - 1) * 16;

		memset(last, 0, 16);
		if (rem)
			memcpy(last, blk, rem);
		last[rem] = 0x80;
		for (j = 0; j < 16; j++)
			last[j] ^= k2[j];
	}

	for (i = 0; i < n - 1; i++) {
		const u8 *blk = msg + i * 16;

		for (j = 0; j < 16; j++)
			y[j] = x[j] ^ blk[j];
		aes_encrypt(&ctx, x, y);
	}

	for (j = 0; j < 16; j++)
		y[j] = x[j] ^ last[j];
	aes_encrypt(&ctx, mac, y);
	memzero_explicit(&ctx, sizeof(ctx));
}

static void zx_aes128_ecb_encrypt(const u8 key[16], const u8 in[16], u8 out[16])
{
	struct crypto_aes_ctx ctx;

	if (aes_expandkey(&ctx, key, 16)) {
		memset(out, 0, 16);
		return;
	}
	aes_encrypt(&ctx, out, in);
	memzero_explicit(&ctx, sizeof(ctx));
}

void zx_xpon_ploam_mic_calc(const u8 key[16], u8 dir, const u8 msg40[40],
			    u8 mic8[8])
{
	u8 buf[41];
	u8 full[16];

	buf[0] = dir;
	memcpy(buf + 1, msg40, 40);
	zx_aes128_cmac(key, buf, sizeof(buf), full);
	memcpy(mic8, full, 8);
	memzero_explicit(full, sizeof(full));
}

static bool zx_xpon_ploam_mic_verify(struct zx_xpon *xpon, const u8 msg[48])
{
	u8 msg_type = msg[2];
	u16 onu_id = get_unaligned_be16(msg);
	u8 key[16], calc[8];
	unsigned long flags;
	bool use_def;

	/* Broadcast messages and pre-registration ONU-ID assignment use default IK */
	use_def = (onu_id >= 0x03fe) ||
		  (msg_type == PLOAMD_BURST_PROFILE) ||
		  (msg_type == PLOAMD_ASSIGN_ONU_ID) ||
		  (msg_type == PLOAMD_DEACTIVATE_ONU_ID) ||
		  (msg_type == PLOAMD_DISABLE_SERIAL_NUMBER) ||
		  (msg_type == PLOAMD_REQUEST_REGISTRATION);

	spin_lock_irqsave(&xpon->keys.lock, flags);
	if (use_def || !xpon->keys.keys_derived)
		memcpy(key, xpon->keys.default_ploam_ik, 16);
	else
		memcpy(key, xpon->keys.ploam_ik, 16);
	spin_unlock_irqrestore(&xpon->keys.lock, flags);

	zx_xpon_ploam_mic_calc(key, 0x01, msg, calc);
	memzero_explicit(key, sizeof(key));
	return memcmp(calc, msg + 40, 8) == 0;
}

int zx_xpon_omci_mic_append(struct zx_xpon *xpon, u8 *pdu, unsigned int body_len)
{
	u8 key[16], full[16];
	u8 stack_buf[64];
	u8 *buf;
	unsigned long flags;

	if (body_len == 0 || body_len > 1980)
		return -EINVAL;

	spin_lock_irqsave(&xpon->keys.lock, flags);
	if (xpon->keys.keys_derived)
		memcpy(key, xpon->keys.omci_ik, 16);
	else
		memcpy(key, xpon->keys.default_ploam_ik, 16);
	spin_unlock_irqrestore(&xpon->keys.lock, flags);

	if (body_len + 1 <= sizeof(stack_buf)) {
		buf = stack_buf;
	} else {
		buf = kmalloc(body_len + 1, GFP_ATOMIC);
		if (!buf) {
			memzero_explicit(key, sizeof(key));
			return -ENOMEM;
		}
	}

	buf[0] = 0x02;
	memcpy(buf + 1, pdu, body_len);
	zx_aes128_cmac(key, buf, body_len + 1, full);
	memcpy(pdu + body_len, full, 4);

	if (buf != stack_buf)
		kfree(buf);
	memzero_explicit(key, sizeof(key));
	memzero_explicit(full, sizeof(full));
	return 0;
}

bool zx_xpon_omci_mic_verify(struct zx_xpon *xpon, const u8 *pdu,
			     unsigned int total_len)
{
	unsigned int body_len;
	u8 key[16], full[16];
	u8 stack_buf[64];
	u8 *buf;
	unsigned long flags;
	bool ok;

	if (total_len < 14 || total_len > 1984)
		return false;
	body_len = total_len - 4;

	spin_lock_irqsave(&xpon->keys.lock, flags);
	if (xpon->keys.keys_derived)
		memcpy(key, xpon->keys.omci_ik, 16);
	else
		memcpy(key, xpon->keys.default_ploam_ik, 16);
	spin_unlock_irqrestore(&xpon->keys.lock, flags);

	if (body_len + 1 <= sizeof(stack_buf)) {
		buf = stack_buf;
	} else {
		buf = kmalloc(body_len + 1, GFP_ATOMIC);
		if (!buf) {
			memzero_explicit(key, sizeof(key));
			return false;
		}
	}

	buf[0] = 0x01;
	memcpy(buf + 1, pdu, body_len);
	zx_aes128_cmac(key, buf, body_len + 1, full);
	ok = memcmp(full, pdu + body_len, 4) == 0;

	if (buf != stack_buf)
		kfree(buf);
	memzero_explicit(key, sizeof(key));
	memzero_explicit(full, sizeof(full));
	return ok;
}

static void zx_derive_session_keys_locked(struct zx_xpon *xpon,
					  const u8 msk[16])
{
	static const u8 label_sk[8] = "SessionK";
	static const u8 label_omci[16] = "OMCIIntegrityKey";
	static const u8 label_ploam[16] = "PLOAMIntegrtyKey";
	static const u8 label_kek[16] = "KeyEncryptionKey";
	u8 seed[24];

	memcpy(seed, xpon->identity.active_identity.serial_number, 8);
	memcpy(seed + 8, xpon->keys.pon_tag, 8);
	memcpy(seed + 16, label_sk, 8);

	memcpy(xpon->keys.msk, msk, 16);
	zx_aes128_cmac(msk, seed, sizeof(seed), xpon->keys.sk);
	zx_aes128_cmac(xpon->keys.sk, label_omci, 16, xpon->keys.omci_ik);
	zx_aes128_cmac(xpon->keys.sk, label_ploam, 16, xpon->keys.ploam_ik);
	zx_aes128_cmac(xpon->keys.sk, label_kek, 16, xpon->keys.kek);
	xpon->keys.keys_derived = true;
	memzero_explicit(seed, sizeof(seed));
}

void zx_xpon_keys_init(struct zx_xpon *xpon)
{
	spin_lock_init(&xpon->keys.lock);
	zx_xpon_keys_reset(xpon);
}

void zx_xpon_keys_reset(struct zx_xpon *xpon)
{
	unsigned long flags;

	spin_lock_irqsave(&xpon->keys.lock, flags);
	memset(xpon->keys.pon_tag, 0, sizeof(xpon->keys.pon_tag));
	xpon->keys.pon_tag_valid = false;
	memset(xpon->keys.default_ploam_ik, 0x55, 16);
	memset(xpon->keys.msk, 0, 16);
	memset(xpon->keys.sk, 0, 16);
	memset(xpon->keys.omci_ik, 0, 16);
	memset(xpon->keys.ploam_ik, 0x55, 16);
	memset(xpon->keys.kek, 0, 16);
	memset(xpon->keys.unicast_key, 0, sizeof(xpon->keys.unicast_key));
	xpon->keys.active_key_idx = 1;
	xpon->keys.msk_override = false;
	xpon->keys.keys_derived = false;
	spin_unlock_irqrestore(&xpon->keys.lock, flags);
}

void zx_xpon_keys_derive_from_regid(struct zx_xpon *xpon, const u8 pon_tag[8])
{
	u8 def_key[16], msk[16];
	unsigned long flags;

	memset(def_key, 0x55, sizeof(def_key));
	zx_aes128_cmac(def_key, xpon->identity.active_identity.registration_id,
		       36, msk);

	spin_lock_irqsave(&xpon->keys.lock, flags);
	memcpy(xpon->keys.pon_tag, pon_tag, 8);
	xpon->keys.pon_tag_valid = true;
	if (!xpon->keys.msk_override)
		zx_derive_session_keys_locked(xpon, msk);
	spin_unlock_irqrestore(&xpon->keys.lock, flags);

	memzero_explicit(msk, sizeof(msk));
}

void zx_xpon_keys_derive_from_msk(struct zx_xpon *xpon, const u8 msk[16])
{
	u8 ack_mic[8];
	u8 msg[40] = {};
	u8 ploam_ik[16];
	unsigned long flags;

	spin_lock_irqsave(&xpon->keys.lock, flags);
	xpon->keys.msk_override = true;
	zx_derive_session_keys_locked(xpon, msk);
	memcpy(ploam_ik, xpon->keys.ploam_ik, 16);
	spin_unlock_irqrestore(&xpon->keys.lock, flags);

	if (xpon->onu_id_valid) {
		put_unaligned_be16(xpon->onu_id, msg);
		msg[2] = PLOAMU_ACKNOWLEDGE;
		msg[4] = 0x01;
		zx_xpon_ploam_mic_calc(ploam_ik, 0x02, msg, ack_mic);
		zx_xpon_hw_write_ack_mic(xpon, ack_mic);
	}
	memzero_explicit(ploam_ik, sizeof(ploam_ik));
}

static void zx_ploam_program_sn_mic_locked(struct zx_xpon *xpon)
{
	u8 msg[40] = {};
	u8 mic[8];
	u32 rnd = zx_xpon_hw_set_random_delay(xpon);

	msg[0] = 0x03;
	msg[1] = 0xff;
	msg[2] = PLOAMU_SERIAL_NUMBER_ONU;
	msg[3] = 0x00;
	memcpy(msg + 4, xpon->identity.active_identity.serial_number, 8);
	put_unaligned_be32(rnd, msg + 12);
	msg[36] = xpon->active_mode == AIROHA_XPON_MODE_XGSPON ? 0x03 : 0x00;

	zx_xpon_ploam_mic_calc(xpon->keys.default_ploam_ik, 0x02, msg, mic);
	zx_xpon_hw_write_sn_mic(xpon, mic);
}

static void zx_ploam_program_reg_and_ack_mics_locked(struct zx_xpon *xpon)
{
	u8 msg[40] = {};
	u8 ploam_ik[16], mic[8];
	unsigned long flags;

	/* Registration PLOAM MIC (for hardware Ranging Grant response in O4) */
	put_unaligned_be16(xpon->onu_id, msg);
	msg[2] = PLOAMU_REGISTRATION;
	msg[3] = 0x00;
	memcpy(msg + 4, xpon->identity.active_identity.registration_id, 36);
	zx_xpon_ploam_mic_calc(xpon->keys.default_ploam_ik, 0x02, msg, mic);
	zx_xpon_hw_write_reg_mic(xpon, mic);

	/* Auto-Ack PLOAM MIC */
	memset(msg, 0, sizeof(msg));
	put_unaligned_be16(xpon->onu_id, msg);
	msg[2] = PLOAMU_ACKNOWLEDGE;
	msg[3] = 0x00;
	msg[4] = 0x01;

	spin_lock_irqsave(&xpon->keys.lock, flags);
	memcpy(ploam_ik, xpon->keys.ploam_ik, 16);
	spin_unlock_irqrestore(&xpon->keys.lock, flags);

	zx_xpon_ploam_mic_calc(ploam_ik, 0x02, msg, mic);
	zx_xpon_hw_write_ack_mic(xpon, mic);
	memzero_explicit(ploam_ik, sizeof(ploam_ik));
}

static void zx_ploam_send_ack_locked(struct zx_xpon *xpon, u8 seq, u8 code)
{
	u8 msg[48] = {};
	u8 ploam_ik[16];
	unsigned long flags;

	put_unaligned_be16(xpon->onu_id, msg);
	msg[2] = PLOAMU_ACKNOWLEDGE;
	msg[3] = seq;
	msg[4] = code;

	spin_lock_irqsave(&xpon->keys.lock, flags);
	memcpy(ploam_ik, xpon->keys.ploam_ik, 16);
	spin_unlock_irqrestore(&xpon->keys.lock, flags);

	zx_xpon_ploam_mic_calc(ploam_ik, 0x02, msg, msg + 40);
	memzero_explicit(ploam_ik, sizeof(ploam_ik));
	zx_xpon_hw_send_ploam(xpon, msg);
}

static void zx_ploam_send_registration_locked(struct zx_xpon *xpon, u8 seq)
{
	u8 msg[48] = {};

	put_unaligned_be16(xpon->onu_id, msg);
	msg[2] = PLOAMU_REGISTRATION;
	msg[3] = seq;
	memcpy(msg + 4, xpon->identity.active_identity.registration_id, 36);
	zx_xpon_ploam_mic_calc(xpon->keys.default_ploam_ik, 0x02, msg,
			       msg + 40);
	zx_xpon_hw_send_ploam(xpon, msg);
}

static void zx_ploam_handle_key_control_locked(struct zx_xpon *xpon,
					       const u8 rx[48])
{
	static const u8 pi_const[16] = "3141592653589793";
	u8 seq = rx[3];
	u8 ctrl_flag = rx[5];
	u8 key_idx = rx[6] ? rx[6] : 1;
	u8 slot = (key_idx - 1) & 1;
	u8 tx[48] = {};
	u8 kek[16], ploam_ik[16], ukey[16];
	unsigned long flags;

	spin_lock_irqsave(&xpon->keys.lock, flags);
	memcpy(kek, xpon->keys.kek, 16);
	memcpy(ploam_ik, xpon->keys.ploam_ik, 16);
	spin_unlock_irqrestore(&xpon->keys.lock, flags);

	if (ctrl_flag == 0) {
		/* Generate_New_Key -> Key_Report (New_Key) */
		u8 enc_key[16];

		get_random_bytes(ukey, sizeof(ukey));
		spin_lock_irqsave(&xpon->keys.lock, flags);
		memcpy(xpon->keys.unicast_key[slot], ukey, 16);
		xpon->keys.active_key_idx = key_idx;
		spin_unlock_irqrestore(&xpon->keys.lock, flags);

		zx_xpon_hw_write_unicast_key(xpon, ukey, key_idx);
		zx_aes128_ecb_encrypt(kek, ukey, enc_key);

		put_unaligned_be16(xpon->onu_id, tx);
		tx[2] = PLOAMU_KEY_REPORT;
		tx[3] = seq;
		tx[4] = 0x00; /* New_Key */
		tx[5] = key_idx;
		tx[6] = 0x00;
		memcpy(tx + 8, enc_key, 16);
		zx_xpon_ploam_mic_calc(ploam_ik, 0x02, tx, tx + 40);
		zx_xpon_hw_send_ploam(xpon, tx);
		memzero_explicit(enc_key, sizeof(enc_key));
	} else if (ctrl_flag == 1) {
		/* Confirm_Key -> Key_Report (Existing_Key / Key_Name) */
		u8 name_in[32], key_name[16];

		spin_lock_irqsave(&xpon->keys.lock, flags);
		memcpy(ukey, xpon->keys.unicast_key[slot], 16);
		xpon->keys.active_key_idx = key_idx;
		spin_unlock_irqrestore(&xpon->keys.lock, flags);

		zx_xpon_hw_write_ugemt_key(xpon, ukey, key_idx);

		memcpy(name_in, ukey, 16);
		memcpy(name_in + 16, pi_const, 16);
		zx_aes128_cmac(kek, name_in, sizeof(name_in), key_name);

		put_unaligned_be16(xpon->onu_id, tx);
		tx[2] = PLOAMU_KEY_REPORT;
		tx[3] = seq;
		tx[4] = 0x01; /* Existing_Key */
		tx[5] = key_idx;
		tx[6] = 0x00;
		memcpy(tx + 8, key_name, 16);
		zx_xpon_ploam_mic_calc(ploam_ik, 0x02, tx, tx + 40);
		zx_xpon_hw_send_ploam(xpon, tx);

		memzero_explicit(name_in, sizeof(name_in));
		memzero_explicit(key_name, sizeof(key_name));
	}

	memzero_explicit(kek, sizeof(kek));
	memzero_explicit(ploam_ik, sizeof(ploam_ik));
	memzero_explicit(ukey, sizeof(ukey));
}

static void zx_xpon_enter_state_locked(struct zx_xpon *xpon,
				       enum zx_xgpon_onu_state next)
{
	enum zx_xgpon_onu_state prev = xpon->onu_state;

	if (prev == next)
		return;

	xpon->onu_state = next;
	switch (next) {
	case ZX_XGPON_O1:
		xpon->onu_id = 0x03ff;
		xpon->onu_id_valid = false;
		xpon->pcs_profile_valid = false;
		xpon->profile_mask = 0;
		xpon->tx_armed = false;
		xpon->service_ready = false;
		xpon->state_deadline_jiffies = 0;
		zx_xpon_keys_reset(xpon);
		zx_xpon_data_path_on_epoch_reset_locked(xpon);
		zx_xpon_hw_set_upstream_enable(xpon, false);
		zx_xpon_hw_set_sn_alloc_enable(xpon, false);
		zx_xpon_hw_set_default_profiles(xpon);
		zx_xpon_hw_tcont_clear_all(xpon);
		zx_xpon_hw_clear_ugemt_key(xpon);
		zx_xpon_hw_set_eqd(xpon, 0, 1);
		zx_xpon_hw_set_onu_state(xpon, ZX_XGPON_O1, 0x03ff);
		if (xpon->omci_netdev)
			netif_carrier_off(xpon->omci_netdev);
		if (xpon->pon_netdev) {
			netif_tx_stop_all_queues(xpon->pon_netdev);
			netif_carrier_off(xpon->pon_netdev);
		}
		break;

	case ZX_XGPON_O2_3:
		xpon->onu_id = 0x03ff;
		xpon->onu_id_valid = false;
		xpon->state_deadline_jiffies = 0;
		zx_xpon_hw_set_onu_state(xpon, ZX_XGPON_O2_3, 0x03ff);
		if (xpon->identity.active_identity.serial_configured)
			zx_xpon_hw_set_sn_alloc_enable(xpon, true);
		break;

	case ZX_XGPON_O4:
		zx_xpon_hw_set_sn_alloc_enable(xpon, false);
		zx_xpon_hw_set_onu_state(xpon, ZX_XGPON_O4, xpon->onu_id);
		xpon->state_deadline_jiffies =
			jiffies + msecs_to_jiffies(ZX_TO1_TIMEOUT_MS);
		break;

	case ZX_XGPON_O5:
		xpon->state_deadline_jiffies = 0;
		zx_xpon_hw_set_onu_state(xpon, ZX_XGPON_O5, xpon->onu_id);
		if (xpon->omci_netdev)
			netif_carrier_on(xpon->omci_netdev);
		break;

	case ZX_XGPON_O6:
		xpon->state_deadline_jiffies =
			jiffies + msecs_to_jiffies(ZX_TO2_TIMEOUT_MS);
		zx_xpon_hw_set_onu_state(xpon, ZX_XGPON_O6, xpon->onu_id);
		break;

	case ZX_XGPON_O7:
		xpon->onu_id = 0x03ff;
		xpon->onu_id_valid = false;
		xpon->tx_armed = false;
		xpon->service_ready = false;
		xpon->state_deadline_jiffies = 0;
		zx_xpon_data_path_on_epoch_reset_locked(xpon);
		zx_xpon_hw_set_upstream_enable(xpon, false);
		zx_xpon_hw_set_sn_alloc_enable(xpon, false);
		zx_xpon_hw_tcont_clear_all(xpon);
		zx_xpon_hw_set_onu_state(xpon, ZX_XGPON_O7, 0x03ff);
		if (xpon->omci_netdev)
			netif_carrier_off(xpon->omci_netdev);
		if (xpon->pon_netdev) {
			netif_tx_stop_all_queues(xpon->pon_netdev);
			netif_carrier_off(xpon->pon_netdev);
		}
		break;
	}

	dev_info(xpon->dev, "XG-PON ONU state %d -> %d (ONU-ID=%u, EQD=%u)\n",
		 prev, next, xpon->onu_id, xpon->eqd);
}

void zx_xpon_ploam_reset_locked(struct zx_xpon *xpon)
{
	xpon->onu_state = ZX_XGPON_O1;
	xpon->onu_id = 0x03ff;
	xpon->onu_id_valid = false;
	xpon->pcs_profile_valid = false;
	xpon->profile_mask = 0;
	xpon->tx_armed = false;
	xpon->service_ready = false;
	xpon->state_deadline_jiffies = 0;
	xpon->eqd = 0;
	zx_xpon_keys_reset(xpon);
	zx_xpon_data_path_on_epoch_reset_locked(xpon);
}

void zx_xpon_ploam_on_sn_configured_locked(struct zx_xpon *xpon)
{
	if (!xpon->identity.active_identity.serial_configured)
		return;
	if (xpon->keys.pon_tag_valid)
		zx_xpon_keys_derive_from_regid(xpon, xpon->keys.pon_tag);
	zx_ploam_program_sn_mic_locked(xpon);
	if (xpon->onu_state == ZX_XGPON_O2_3 && xpon->pcs_profile_valid) {
		zx_xpon_hw_set_sn_alloc_enable(xpon, true);
		zx_xpon_hw_set_upstream_enable(xpon, true);
		xpon->tx_armed = true;
	}
}

void zx_xpon_ploam_on_sync_change_locked(struct zx_xpon *xpon, bool synced)
{
	if (synced) {
		if (xpon->onu_state == ZX_XGPON_O1) {
			zx_xpon_enter_state_locked(xpon, ZX_XGPON_O2_3);
		} else if (xpon->onu_state == ZX_XGPON_O6) {
			xpon->stats.recovery_count++;
			zx_xpon_enter_state_locked(xpon, ZX_XGPON_O5);
		}
	} else {
		if (xpon->onu_state == ZX_XGPON_O5) {
			xpon->stats.phy_lof_count++;
			zx_xpon_enter_state_locked(xpon, ZX_XGPON_O6);
		} else if (xpon->onu_state == ZX_XGPON_O2_3 ||
			   xpon->onu_state == ZX_XGPON_O4) {
			xpon->stats.phy_lof_count++;
			zx_xpon_enter_state_locked(xpon, ZX_XGPON_O1);
		}
	}
}

void zx_xpon_ploam_tick_locked(struct zx_xpon *xpon)
{
	if (!xpon->state_deadline_jiffies ||
	    time_before(jiffies, xpon->state_deadline_jiffies))
		return;

	if (xpon->onu_state == ZX_XGPON_O4) {
		dev_warn(xpon->dev, "TO1 ranging timer expired in O4, returning to O2_3\n");
		xpon->stats.recovery_count++;
		zx_xpon_enter_state_locked(xpon, ZX_XGPON_O1);
		if (xpon->xgtc_sync)
			zx_xpon_enter_state_locked(xpon, ZX_XGPON_O2_3);
	} else if (xpon->onu_state == ZX_XGPON_O6) {
		dev_warn(xpon->dev, "TO2 LODS timer expired in O6, returning to O1\n");
		xpon->stats.recovery_count++;
		zx_xpon_enter_state_locked(xpon, ZX_XGPON_O1);
		if (xpon->xgtc_sync)
			zx_xpon_enter_state_locked(xpon, ZX_XGPON_O2_3);
	}
}

void zx_xpon_ploam_handle_rx_locked(struct zx_xpon *xpon, const u8 msg[48])
{
	u16 dst_onu = get_unaligned_be16(msg);
	u8 msg_type = msg[2];
	u8 seq = msg[3];

	/* Filter unicast PLOAM messages not addressed to us */
	if (dst_onu != 0x03ff &&
	    (!xpon->onu_id_valid || dst_onu != xpon->onu_id))
		return;

	if (!zx_xpon_ploam_mic_verify(xpon, msg)) {
		xpon->stats.ploam_mic_err++;
		dev_warn_ratelimited(xpon->dev,
				     "PLOAM MIC check failed: onu=%u type=0x%02x seq=%u state=%d\n",
				     dst_onu, msg_type, seq, xpon->onu_state);
		return;
	}

	/* Hardware ranging-time ack gate (0x1650b) matches zte_xgpon.ko */
	zx_xmac_write(xpon, 0x1650b, msg_type == PLOAMD_RANGING_TIME ? 1U : 0U);

	/* Emergency stop: Disable_Serial_Number */
	if (msg_type == PLOAMD_DISABLE_SERIAL_NUMBER) {
		u8 ctrl = msg[4];
		bool match_sn = memcmp(msg + 5,
				       xpon->identity.active_identity.serial_number,
				       8) == 0;

		if (ctrl == 0xff && match_sn) {
			dev_warn(xpon->dev, "OLT sent Disable_Serial_Number -> O7\n");
			zx_xpon_enter_state_locked(xpon, ZX_XGPON_O7);
			return;
		}
		if ((ctrl == 0x0f && match_sn) || ctrl == 0x00 || ctrl == 0xf0) {
			if (xpon->onu_state == ZX_XGPON_O7) {
				zx_xpon_enter_state_locked(xpon, ZX_XGPON_O1);
				if (xpon->xgtc_sync)
					zx_xpon_enter_state_locked(xpon,
								   ZX_XGPON_O2_3);
			}
			return;
		}
	}

	if (xpon->onu_state == ZX_XGPON_O7)
		return;

	/* Ensure O1 transitions to O2_3 as soon as valid downstream PLOAM arrives */
	if (xpon->onu_state == ZX_XGPON_O1)
		zx_xpon_enter_state_locked(xpon, ZX_XGPON_O2_3);

	switch (msg_type) {
	case PLOAMD_BURST_PROFILE: {
		int prof_ret = zx_xpon_hw_set_profile(xpon, msg);

		if (prof_ret == 0) {
			xpon->profile_mask |= BIT(msg[4] & 0x3);
			xpon->pcs_profile_valid = true;
			if (xpon->onu_state == ZX_XGPON_O5) {
				if (!xpon->keys.keys_derived)
					zx_xpon_keys_derive_from_regid(xpon,
								       msg + 25);
				if (dst_onu != 0x03ff)
					zx_ploam_send_ack_locked(xpon, seq, 0);
				break;
			}
			zx_xpon_hw_set_upstream_speed_para(xpon);
			zx_xpon_keys_derive_from_regid(xpon, msg + 25);
			if (xpon->identity.active_identity.serial_configured) {
				zx_ploam_program_sn_mic_locked(xpon);
				if (xpon->onu_state == ZX_XGPON_O2_3) {
					zx_xpon_hw_set_sn_alloc_enable(xpon,
								       true);
					zx_xpon_hw_set_upstream_enable(xpon,
								       true);
					xpon->tx_armed = true;
				} else if (xpon->onu_id_valid) {
					zx_ploam_program_reg_and_ack_mics_locked(xpon);
				}
			}
		} else if (prof_ret == -EOPNOTSUPP &&
			   xpon->onu_state == ZX_XGPON_O5 &&
			   dst_onu != 0x03ff) {
			zx_ploam_send_ack_locked(xpon, seq, 0);
		}
		break;
	}

	case PLOAMD_ASSIGN_ONU_ID:
		if (!xpon->identity.active_identity.serial_configured)
			break;
		if (memcmp(msg + 6,
			   xpon->identity.active_identity.serial_number,
			   8) != 0)
			break;

		xpon->onu_id = get_unaligned_be16(msg + 4) & 0x03ffU;
		xpon->onu_id_valid = true;
		zx_ploam_program_reg_and_ack_mics_locked(xpon);
		zx_xpon_hw_create_omcc(xpon, xpon->onu_id);
		zx_xpon_hw_set_upstream_enable(xpon, true);
		xpon->tx_armed = true;
		zx_xpon_enter_state_locked(xpon, ZX_XGPON_O4);
		break;

	case PLOAMD_RANGING_TIME:
		if (!xpon->onu_id_valid || dst_onu == 0x03ff)
			break;
		zx_xpon_hw_set_eqd(xpon, get_unaligned_be32(msg + 5), msg[4]);
		zx_ploam_send_ack_locked(xpon, seq, 0);
		if (xpon->onu_state == ZX_XGPON_O4)
			zx_xpon_enter_state_locked(xpon, ZX_XGPON_O5);
		break;

	case PLOAMD_DEACTIVATE_ONU_ID:
		if (xpon->onu_state >= ZX_XGPON_O2_3) {
			dev_info(xpon->dev, "OLT sent Deactivate_ONU-ID\n");
			zx_xpon_enter_state_locked(xpon, ZX_XGPON_O1);
			if (xpon->xgtc_sync)
				zx_xpon_enter_state_locked(xpon, ZX_XGPON_O2_3);
		}
		break;

	case PLOAMD_REQUEST_REGISTRATION:
		if (xpon->onu_state == ZX_XGPON_O5 && xpon->onu_id_valid)
			zx_ploam_send_registration_locked(xpon, seq);
		break;

	case PLOAMD_ASSIGN_ALLOC_ID:
		if (xpon->onu_state == ZX_XGPON_O5 && xpon->onu_id_valid) {
			u16 alloc_id = get_unaligned_be16(msg + 4) & 0x3fffU;
			u8 alloc_type = msg[6];

			if (alloc_type == 0xff)
				zx_xpon_hw_tcont_remove(xpon, alloc_id);
			else
				zx_xpon_hw_tcont_alloc(xpon, alloc_id);
			zx_xpon_data_path_reconcile_locked(xpon);
			zx_ploam_send_ack_locked(xpon, seq, 0);
		}
		break;

	case PLOAMD_KEY_CONTROL:
		if (xpon->onu_state == ZX_XGPON_O5 && xpon->onu_id_valid)
			zx_ploam_handle_key_control_locked(xpon, msg);
		break;

	case PLOAMD_SLEEP_ALLOW:
		/* No sleep mode requested; ignore / ack if unicast */
		break;

	default:
		if (dst_onu != 0x03ff && xpon->onu_state == ZX_XGPON_O5)
			zx_ploam_send_ack_locked(xpon, seq, 3);
		break;
	}
}
