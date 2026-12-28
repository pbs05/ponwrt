// SPDX-License-Identifier: GPL-2.0-only
/*
 * airoha-soc-ctl - clean-room Airoha SoC/xPON/PPE/NPU diagnostic CLI.
 *
 * All hardware access goes through raw Generic Netlink; there is no libnl
 * dependency and no direct register or MMIO access.
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "airoha_nl.h"
#include "airoha_netlink_uapi.h"

#include <linux/netlink.h>

#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define SOC_PPE_SRAM_ENTRIES_PER_PPE 8192U
#define SOC_PPE_DRAM_ENTRIES         16384U

static bool g_json;

static void json_string(const char *value)
{
	const unsigned char *p = (const unsigned char *)(value != NULL ? value : "");

	putchar('"');
	for (; *p != '\0'; p++) {
		switch (*p) {
		case '"':
			fputs("\\\"", stdout);
			break;
		case '\\':
			fputs("\\\\", stdout);
			break;
		case '\b':
			fputs("\\b", stdout);
			break;
		case '\f':
			fputs("\\f", stdout);
			break;
		case '\n':
			fputs("\\n", stdout);
			break;
		case '\r':
			fputs("\\r", stdout);
			break;
		case '\t':
			fputs("\\t", stdout);
			break;
		default:
			if (*p < 0x20)
				printf("\\u%04x", (unsigned int)*p);
			else
				putchar(*p);
			break;
		}
	}
	putchar('"');
}

static int read_error(const struct airoha_nl *nl, const char *what)
{
	fprintf(stderr, "airoha-soc-ctl: %s: %s\n", what, airoha_nl_error(nl));
	return 1;
}

static int control_fail(const char *fmt, ...)
{
	char message[512];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(message, sizeof(message), fmt, ap);
	va_end(ap);
	if (g_json) {
		fputs("{\"ok\":false,\"error\":", stdout);
		json_string(message);
		fputs("}\n", stdout);
	} else {
		fprintf(stderr, "airoha-soc-ctl: %s\n", message);
	}
	return 1;
}

static int control_ok(void)
{
	if (g_json) {
		fputs("{\"ok\":true}\n", stdout);
	} else {
		fputs("ok\n", stdout);
	}
	return 0;
}

static bool parse_u32(const char *text, uint32_t *out)
{
	char *end = NULL;
	unsigned long value;

	if (text == NULL || *text == '\0')
		return false;
	errno = 0;
	if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
		value = strtoul(text, &end, 16);
	else
		value = strtoul(text, &end, 10);
	if (errno != 0 || end == text || *end != '\0' || value > 0xffffffffUL)
		return false;
	*out = (uint32_t)value;
	return true;
}

static bool parse_u64(const char *text, uint64_t *out)
{
	char *end = NULL;
	unsigned long long value;

	if (text == NULL || *text == '\0')
		return false;
	errno = 0;
	if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
		value = strtoull(text, &end, 16);
	else
		value = strtoull(text, &end, 10);
	if (errno != 0 || end == text || *end != '\0')
		return false;
	*out = (uint64_t)value;
	return true;
}

static const char *option_value(int argc, char **argv, const char *name)
{
	int i;

	for (i = 2; i + 1 < argc; i++) {
		if (strcmp(argv[i], name) == 0)
			return argv[i + 1];
	}
	return NULL;
}

static int get_attr_u8(const uint8_t *attrs, size_t len, uint16_t type, uint8_t *value)
{
	struct airoha_nl_attr attr;
	int rc = airoha_nl_attr_find(attrs, len, type, &attr);

	if (rc <= 0)
		return rc == 0 ? -ENOENT : rc;
	return airoha_nl_attr_get_u8(&attr, value);
}

static int get_attr_u32(const uint8_t *attrs, size_t len, uint16_t type, uint32_t *value)
{
	struct airoha_nl_attr attr;
	int rc = airoha_nl_attr_find(attrs, len, type, &attr);

	if (rc <= 0)
		return rc == 0 ? -ENOENT : rc;
	return airoha_nl_attr_get_u32(&attr, value);
}

static int get_attr_u64(const uint8_t *attrs, size_t len, uint16_t type, uint64_t *value)
{
	struct airoha_nl_attr attr;
	int rc = airoha_nl_attr_find(attrs, len, type, &attr);

	if (rc <= 0)
		return rc == 0 ? -ENOENT : rc;
	return airoha_nl_attr_get_u64(&attr, value);
}

static int get_attr_string(const uint8_t *attrs, size_t len, uint16_t type, char *out, size_t cap)
{
	struct airoha_nl_attr attr;
	int rc = airoha_nl_attr_find(attrs, len, type, &attr);

	if (rc <= 0)
		return rc == 0 ? -ENOENT : rc;
	return airoha_nl_attr_get_string(&attr, out, cap);
}

static int resolve_family_checked(struct airoha_nl *nl, const char *name, uint16_t *family)
{
	int rc = airoha_nl_resolve_family(nl, name, family);

	if (rc < 0)
		return rc;
	return 0;
}

static const char *pon_mode_name(uint32_t mode)
{
	switch (mode) {
	case 0:
		return "off";
	case 1:
		return "gpon";
	case 2:
		return "xgpon";
	case 3:
		return "xgspon";
	case 4:
		return "epon-1g";
	case 5:
		return "10gepon-asym";
	case 6:
		return "10gepon-sym";
	default:
		return "unknown";
	}
}

static const char *line_state_name(uint32_t state)
{
	switch (state) {
	case 0:
		return "down";
	case 1:
		return "registering";
	case 2:
		return "online (O5)";
	default:
		return "unknown";
	}
}

static const char *ploam_state_name(uint32_t mode, uint32_t state)
{
	if (mode == 4 || mode == 5 || mode == 6) {
		switch (state) {
		case 0:
			return "offline";
		case 3:
			return "registering/discovery";
		case 5:
			return "registered/operational";
		default:
			return "unknown";
		}
	}
	switch (state) {
	case 0:
		return "off";
	case 1:
		return "O1 initial";
	case 2:
		return "O2 standby";
	case 3:
		return "O3 serial number";
	case 4:
		return "O4 ranging";
	case 5:
		return "O5 operation";
	case 6:
		return "O6 popup";
	case 7:
		return "O7 emergency stop";
	default:
		return "unknown";
	}
}

static const char *npu_role_name(uint32_t role)
{
	switch (role) {
	case 0:
		return "off";
	case 1:
		return "supervisor";
	case 2:
		return "wfo-rx";
	case 3:
		return "wfo-tx";
	case 4:
		return "dba";
	case 5:
		return "tunnel";
	case 6:
		return "m2u";
	case 7:
		return "sqm";
	case 8:
		return "tr471";
	case 9:
		return "dpi";
	case 10:
		return "sqm-dl";
	case 11:
		return "tunnel-decap";
	default:
		return "unknown";
	}
}

static bool role_from_string(const char *text, uint32_t *role)
{
	uint32_t value;

	if (parse_u32(text, &value)) {
		if (value <= AIROHA_NPU_ROLE_MAX) {
			*role = value;
			return true;
		}
		return false;
	}
	if (strcmp(text, "off") == 0 || strcmp(text, "disabled") == 0) {
		*role = 0;
	} else if (strcmp(text, "supervisor") == 0 || strcmp(text, "control") == 0) {
		*role = 1;
	} else if (strcmp(text, "wfo-rx") == 0 || strcmp(text, "wifi-rx") == 0 || strcmp(text, "wed-rx") == 0) {
		*role = 2;
	} else if (strcmp(text, "wfo-tx") == 0 || strcmp(text, "wifi-tx") == 0 || strcmp(text, "codel") == 0) {
		*role = 3;
	} else if (strcmp(text, "dba") == 0 || strcmp(text, "xpon-dba") == 0) {
		*role = 4;
	} else if (strcmp(text, "tunnel") == 0 || strcmp(text, "tunnel-ipv6") == 0 ||
		   strcmp(text, "tunnel-encap") == 0 || strcmp(text, "tunnel_encap") == 0) {
		*role = 5;
	} else if (strcmp(text, "m2u") == 0 || strcmp(text, "iptv-m2u") == 0) {
		*role = 6;
	} else if (strcmp(text, "sqm") == 0 || strcmp(text, "fq-codel") == 0 ||
		   strcmp(text, "sqm-ul") == 0 || strcmp(text, "sqm_ul") == 0) {
		*role = 7;
	} else if (strcmp(text, "tr471") == 0 || strcmp(text, "tr-471") == 0) {
		*role = 8;
	} else if (strcmp(text, "dpi") == 0 || strcmp(text, "dpi-audit") == 0 ||
		   strcmp(text, "dpi_audit") == 0) {
		*role = 9;
	} else if (strcmp(text, "sqm-dl") == 0 || strcmp(text, "sqm_dl") == 0) {
		*role = 10;
	} else if (strcmp(text, "tunnel-decap") == 0 || strcmp(text, "tunnel_decap") == 0) {
		*role = 11;
	} else {
		return false;
	}
	return true;
}

/* ------------------------------------------------------------------ */
/* caps                                                                */
/* ------------------------------------------------------------------ */

struct caps_result {
	uint32_t chip_family;
	uint32_t chip_revision;
	uint32_t hart_count;
	uint32_t driver_abi;
	uint8_t has_ppe2;
	uint8_t has_fttr_olt;
	int seen;
};

static int caps_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
		   const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct caps_result *out = ctx;
	int rc;

	(void)cmd;
	(void)version;
	if (out->seen)
		return 0;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_SOC_A_CHIP_FAMILY, &out->chip_family);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_SOC_A_CHIP_REVISION, &out->chip_revision);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_SOC_A_HART_COUNT, &out->hart_count);
	if (rc < 0)
		goto fail;
	rc = get_attr_u8(attrs, attrs_len, AIROHA_SOC_A_HAS_PPE2, &out->has_ppe2);
	if (rc < 0)
		goto fail;
	rc = get_attr_u8(attrs, attrs_len, AIROHA_SOC_A_HAS_FTTR_OLT, &out->has_fttr_olt);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_SOC_A_DRIVER_ABI, &out->driver_abi);
	if (rc < 0)
		goto fail;
	out->seen = 1;
	return 0;
fail:
	airoha_nl_seterror(nl, "caps reply missing or malformed attribute");
	return rc;
}

static const char *soc_chip_name(uint32_t family, char *buf, size_t cap)
{
	switch (family) {
	case 0x7581U:
	case 0x000eU:
		return "AN7581";
	case 0x7583U:
		return "AN7583";
	case 0x7552U:
		return "AN7552";
	default:
		snprintf(buf, cap, "0x%04" PRIx32, family);
		return buf;
	}
}

static int cmd_caps(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct caps_result caps;
	char chip_buf[16];
	const char *chip_name;
	uint16_t family;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	rc = resolve_family_checked(&nl, AIROHA_NL_SOC_FAMILY, &family);
	if (rc < 0) {
		read_error(&nl, "resolve " AIROHA_NL_SOC_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&caps, 0, sizeof(caps));
	airoha_nl_msg_init(&msg, family, AIROHA_SOC_CMD_GET_CAPS, AIROHA_NL_VERSION, 0);
	rc = airoha_nl_transact(&nl, &msg, caps_cb, &caps);
	airoha_nl_close(&nl);
	if (rc < 0 || !caps.seen)
		return read_error(&nl, "GET_CAPS");

	chip_name = soc_chip_name(caps.chip_family, chip_buf, sizeof(chip_buf));
	if (g_json) {
		fputs("{\"chip_name\":", stdout);
		json_string(chip_name);
		printf(",\"chip_family\":%" PRIu32 ",\"chip_revision\":%" PRIu32
		       ",\"hart_count\":%" PRIu32 ",\"has_ppe2\":%s,\"has_fttr_olt\":%s"
		       ",\"driver_abi\":%" PRIu32 "}\n",
		       caps.chip_family, caps.chip_revision, caps.hart_count,
		       caps.has_ppe2 ? "true" : "false",
		       caps.has_fttr_olt ? "true" : "false", caps.driver_abi);
	} else {
		printf("Chip: %s (0x%04" PRIx32 " rev %" PRIu32 ")\n",
		       chip_name, caps.chip_family, caps.chip_revision);
		printf("NPU hart count: %" PRIu32 "\n", caps.hart_count);
		printf("PPE2 present: %s\n", caps.has_ppe2 ? "yes" : "no");
		printf("FTTR OLT present: %s\n", caps.has_fttr_olt ? "yes" : "no");
		printf("Driver ABI: %" PRIu32 "\n", caps.driver_abi);
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* xPON state/auth/tconts/bosa                                         */
/* ------------------------------------------------------------------ */

struct xpon_state_result {
	uint32_t mode;
	uint32_t line_state;
	uint32_t ploam_state;
	uint32_t tx_disable;
	uint32_t supported_modes;
	char netdev[64];
	int has_supported_modes;
	int seen;
};

static int xpon_state_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
			 const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct xpon_state_result *out = ctx;
	uint8_t txd = 0;
	int rc;

	(void)cmd;
	(void)version;
	if (out->seen)
		return 0;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_MODE, &out->mode);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_LINE_STATE, &out->line_state);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_PLOAM_STATE, &out->ploam_state);
	if (rc < 0)
		goto fail;
	rc = get_attr_string(attrs, attrs_len, AIROHA_XPON_A_NETDEV, out->netdev, sizeof(out->netdev));
	if (rc < 0)
		goto fail;
	rc = get_attr_u8(attrs, attrs_len, AIROHA_XPON_A_TX_DISABLE, &txd);
	if (rc == 0)
		out->tx_disable = txd != 0;
	if (get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_SUPPORTED_MODES,
			 &out->supported_modes) == 0)
		out->has_supported_modes = 1;
	out->seen = 1;
	return 0;
fail:
	airoha_nl_seterror(nl, "GET_STATE reply missing or malformed attribute");
	return rc;
}

static int cmd_xpon_state(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct xpon_state_result st;
	uint16_t family;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_XPON_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_XPON_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&st, 0, sizeof(st));
	airoha_nl_msg_init(&msg, family, AIROHA_XPON_CMD_GET_STATE, AIROHA_NL_VERSION, 0);
	rc = airoha_nl_transact(&nl, &msg, xpon_state_cb, &st);
	airoha_nl_close(&nl);
	if (rc < 0 || !st.seen)
		return read_error(&nl, "GET_STATE");

	if (g_json) {
		printf("{\"mode\":%" PRIu32 ",\"line_state\":%" PRIu32
		       ",\"ploam_state\":%" PRIu32 ",\"netdev\":",
		       st.mode, st.line_state, st.ploam_state);
		json_string(st.netdev);
		if (st.has_supported_modes) {
			uint32_t m;
			int first = 1;

			fputs(",\"supported_modes\":[", stdout);
			for (m = 0; m <= 6; m++) {
				if (!(st.supported_modes & (1U << m)))
					continue;
				if (!first)
					fputc(',', stdout);
				printf("%" PRIu32, m);
				first = 0;
			}
			fputc(']', stdout);
		}
		fputs("}\n", stdout);
	} else {
		printf("Mode: %s (%" PRIu32 ")\n", pon_mode_name(st.mode), st.mode);
		printf("Line state: %s (%" PRIu32 ")\n", line_state_name(st.line_state), st.line_state);
		printf("PLOAM state: %s (%" PRIu32 ")\n",
		       ploam_state_name(st.mode, st.ploam_state), st.ploam_state);
		printf("Netdev: %s\n", st.netdev[0] != '\0' ? st.netdev : "(none)");
		printf("TX disable: %s\n", st.tx_disable ? "yes" : "no");
		if (st.has_supported_modes) {
			uint32_t m;
			int first = 1;

			fputs("Supported modes: ", stdout);
			for (m = 0; m <= 6; m++) {
				if (!(st.supported_modes & (1U << m)))
					continue;
				if (!first)
					fputs(", ", stdout);
				printf("%s (%" PRIu32 ")", pon_mode_name(m), m);
				first = 0;
			}
			fputc('\n', stdout);
		}
	}
	return 0;
}

struct xpon_auth_result {
	char loid[128];
	char password[128];
	uint8_t ploam_password[AIROHA_NL_PLOAM_PASSWORD_LEN];
	size_t ploam_password_len;
	uint8_t reg_id_bytes[AIROHA_NL_REG_ID_LEN];
	size_t reg_id_len;
	uint8_t serial[AIROHA_NL_SERIAL_NUMBER_LEN];
	uint32_t reg_id;
	char vendor[128];
	uint8_t onu_mac[AIROHA_NL_MAC_LEN];
	uint8_t factory_mac[AIROHA_NL_MAC_LEN];
	int have_onu_mac;
	int have_factory_mac;
	uint8_t onu_mac_override;
	uint8_t auth_valid;
	int seen;
};

static bool is_alnum_ascii(uint8_t c)
{
	return (c >= 'A' && c <= 'Z') ||
	       (c >= 'a' && c <= 'z') ||
	       (c >= '0' && c <= '9');
}

static void format_serial_ascii(const uint8_t serial[AIROHA_NL_SERIAL_NUMBER_LEN],
				char out[13])
{
	size_t i;
	bool nonzero = false;

	out[0] = '\0';
	for (i = 0; i < AIROHA_NL_SERIAL_NUMBER_LEN; i++) {
		if (serial[i] != 0)
			nonzero = true;
	}
	if (!nonzero)
		return;
	for (i = 0; i < 4; i++) {
		if (!is_alnum_ascii(serial[i]))
			return;
	}
	snprintf(out, 13, "%c%c%c%c%02x%02x%02x%02x",
		 (char)serial[0], (char)serial[1], (char)serial[2], (char)serial[3],
		 serial[4], serial[5], serial[6], serial[7]);
}

static void format_mac_str(const uint8_t mac[AIROHA_NL_MAC_LEN], char out[18])
{
	snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x",
		 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static int xpon_auth_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
			const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct xpon_auth_result *out = ctx;
	struct airoha_nl_attr attr;
	int rc;

	(void)cmd;
	(void)version;
	if (out->seen)
		return 0;
	rc = get_attr_string(attrs, attrs_len, AIROHA_XPON_A_LOID, out->loid, sizeof(out->loid));
	if (rc < 0)
		goto fail;
	rc = get_attr_string(attrs, attrs_len, AIROHA_XPON_A_PASSWORD, out->password,
			     sizeof(out->password));
	if (rc < 0)
		goto fail;
	rc = airoha_nl_attr_find(attrs, attrs_len, AIROHA_XPON_A_PLOAM_PASSWORD, &attr);
	if (rc < 0)
		goto fail;
	if (rc > 0) {
		if (attr.len > sizeof(out->ploam_password)) {
			rc = -EPROTO;
			goto fail;
		}
		if (attr.len > 0)
			memcpy(out->ploam_password, attr.data, attr.len);
		out->ploam_password_len = attr.len;
	}
	rc = airoha_nl_attr_find(attrs, attrs_len, AIROHA_XPON_A_REG_ID_BYTES, &attr);
	if (rc < 0)
		goto fail;
	if (rc > 0) {
		if (attr.len > sizeof(out->reg_id_bytes)) {
			rc = -EPROTO;
			goto fail;
		}
		if (attr.len > 0)
			memcpy(out->reg_id_bytes, attr.data, attr.len);
		out->reg_id_len = attr.len;
	}
	rc = airoha_nl_attr_find(attrs, attrs_len, AIROHA_XPON_A_SERIAL_NUMBER, &attr);
	if (rc <= 0 || attr.len != sizeof(out->serial))
		goto fail;
	memcpy(out->serial, attr.data, sizeof(out->serial));
	rc = get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_REG_ID, &out->reg_id);
	if (rc < 0)
		goto fail;
	rc = get_attr_string(attrs, attrs_len, AIROHA_XPON_A_VENDOR, out->vendor, sizeof(out->vendor));
	if (rc < 0)
		goto fail;
	rc = airoha_nl_attr_find(attrs, attrs_len, AIROHA_XPON_A_ONU_MAC, &attr);
	if (rc < 0)
		goto fail;
	if (rc > 0) {
		if (attr.len != sizeof(out->onu_mac)) {
			rc = -EPROTO;
			goto fail;
		}
		memcpy(out->onu_mac, attr.data, sizeof(out->onu_mac));
		out->have_onu_mac = 1;
	}
	rc = airoha_nl_attr_find(attrs, attrs_len, AIROHA_XPON_A_FACTORY_MAC, &attr);
	if (rc < 0)
		goto fail;
	if (rc > 0) {
		if (attr.len != sizeof(out->factory_mac)) {
			rc = -EPROTO;
			goto fail;
		}
		memcpy(out->factory_mac, attr.data, sizeof(out->factory_mac));
		out->have_factory_mac = 1;
	}
	rc = get_attr_u8(attrs, attrs_len, AIROHA_XPON_A_ONU_MAC_OVERRIDE, &out->onu_mac_override);
	if (rc < 0 && rc != -ENOENT)
		goto fail;
	rc = get_attr_u8(attrs, attrs_len, AIROHA_XPON_A_AUTH_VALID, &out->auth_valid);
	if (rc < 0)
		goto fail;
	out->seen = 1;
	return 0;
fail:
	airoha_nl_seterror(nl, "GET_AUTH reply missing or malformed attribute");
	return rc < 0 ? rc : -EPROTO;
}

static int cmd_xpon_auth(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct xpon_auth_result auth;
	uint16_t family;
	char serial_hex[AIROHA_NL_SERIAL_NUMBER_LEN * 2 + 1];
	char serial_ascii[13];
	char onu_mac_str[18] = "";
	char factory_mac_str[18] = "";
	size_t pw_len;
	size_t i;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_XPON_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_XPON_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&auth, 0, sizeof(auth));
	airoha_nl_msg_init(&msg, family, AIROHA_XPON_CMD_GET_AUTH, AIROHA_NL_VERSION, 0);
	rc = airoha_nl_transact(&nl, &msg, xpon_auth_cb, &auth);
	airoha_nl_close(&nl);
	if (rc < 0 || !auth.seen)
		return read_error(&nl, "GET_AUTH");
	for (i = 0; i < sizeof(auth.serial); i++)
		sprintf(serial_hex + i * 2, "%02x", auth.serial[i]);
	serial_hex[sizeof(auth.serial) * 2] = '\0';
	format_serial_ascii(auth.serial, serial_ascii);
	if (auth.have_onu_mac)
		format_mac_str(auth.onu_mac, onu_mac_str);
	if (auth.have_factory_mac)
		format_mac_str(auth.factory_mac, factory_mac_str);
	pw_len = strlen(auth.password);
	if (g_json) {
		fputs("{\"loid\":", stdout);
		json_string(auth.loid);
		fputs(",\"password\":", stdout);
		json_string(pw_len > 0 ? "***" : "");
		printf(",\"password_set\":%s,\"password_len\":%zu",
		       pw_len > 0 ? "true" : "false", pw_len);
		printf(",\"ploam_password_set\":%s,\"ploam_password_len\":%zu",
		       auth.ploam_password_len > 0 ? "true" : "false",
		       auth.ploam_password_len);
		printf(",\"reg_id_set\":%s,\"reg_id_len\":%zu",
		       auth.reg_id_len > 0 ? "true" : "false",
		       auth.reg_id_len);
		fputs(",\"serial_number\":", stdout);
		json_string(serial_hex);
		fputs(",\"serial_ascii\":", stdout);
		json_string(serial_ascii);
		printf(",\"reg_id\":%" PRIu32 ",\"vendor\":", auth.reg_id);
		json_string(auth.vendor);
		fputs(",\"onu_mac\":", stdout);
		json_string(onu_mac_str);
		fputs(",\"factory_mac\":", stdout);
		json_string(factory_mac_str);
		printf(",\"onu_mac_override\":%s",
		       auth.onu_mac_override ? "true" : "false");
		printf(",\"auth_valid\":%s}\n", auth.auth_valid ? "true" : "false");
	} else {
		printf("LOID: %s\n", auth.loid[0] != '\0' ? auth.loid : "(not set)");
		if (pw_len > 0)
			printf("LOID password: *** (redacted, %zu bytes)\n", pw_len);
		else
			puts("LOID password: (not set)");
		if (auth.ploam_password_len > 0)
			printf("PLOAM password: *** (redacted, %zu bytes)\n",
			       auth.ploam_password_len);
		else
			puts("PLOAM password: (not set)");
		if (auth.reg_id_len > 0)
			printf("Registration-ID: *** (redacted, %zu bytes)\n",
			       auth.reg_id_len);
		else
			puts("Registration-ID: (not set)");
		if (serial_ascii[0] != '\0')
			printf("Serial number: %s (%s)\n", serial_hex, serial_ascii);
		else
			printf("Serial number: %s\n", serial_hex);
		printf("Registration ID (u32): %" PRIu32 "\n", auth.reg_id);
		printf("Vendor: %s\n", auth.vendor[0] != '\0' ? auth.vendor : "(not set)");
		printf("ONU MAC: %s%s\n",
		       onu_mac_str[0] != '\0' ? onu_mac_str : "(unavailable)",
		       auth.have_onu_mac ? (auth.onu_mac_override ? " (override)" : " (factory)") : "");
		printf("Factory MAC: %s\n",
		       factory_mac_str[0] != '\0' ? factory_mac_str : "(unavailable)");
		printf("Auth valid: %s\n", auth.auth_valid ? "yes" : "no");
	}
	return 0;
}

struct tcont_record {
	uint32_t tcont;
	uint32_t gem_or_llid;
	uint32_t outer_vid;
	uint8_t valid;
	int have_tcont;
};

struct tconts_result {
	struct tcont_record records[32];
	size_t count;
	int current;
	int seen;
};

static int tconts_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
		     const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct tconts_result *out = ctx;
	struct airoha_nl_attr attr;
	size_t offset = 0;
	int rc;

	(void)cmd;
	(void)version;
	out->current = -1;
	while ((rc = airoha_nl_attr_next(attrs, attrs_len, &attr, &offset)) > 0) {
		switch (attr.type) {
		case AIROHA_XPON_A_TCONT:
			if (out->count >= ARRAY_SIZE(out->records)) {
				airoha_nl_seterror(nl, "more than 32 T-CONT records");
				return -EOVERFLOW;
			}
			out->current = (int)out->count++;
			out->records[out->current].have_tcont = 1;
			rc = airoha_nl_attr_get_u32(&attr, &out->records[out->current].tcont);
			break;
		case AIROHA_XPON_A_GEM_OR_LLID:
			if (out->current < 0)
				goto malformed;
			rc = airoha_nl_attr_get_u32(&attr,
						    &out->records[out->current].gem_or_llid);
			break;
		case AIROHA_XPON_A_OUTER_VID:
			if (out->current < 0)
				goto malformed;
			rc = airoha_nl_attr_get_u32(&attr,
						    &out->records[out->current].outer_vid);
			break;
		case AIROHA_XPON_A_TCONT_VALID:
			if (out->current < 0)
				goto malformed;
			rc = airoha_nl_attr_get_u8(&attr, &out->records[out->current].valid);
			break;
		default:
			rc = 0;
			break;
		}
		if (rc < 0)
			goto malformed;
	}
	if (rc < 0)
		goto malformed;
	out->seen = 1;
	return 0;
malformed:
	airoha_nl_seterror(nl, "GET_TCONTS reply has a malformed attribute group");
	return rc < 0 ? rc : -EPROTO;
}

static int cmd_xpon_tconts(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct tconts_result result;
	uint16_t family;
	size_t i;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_XPON_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_XPON_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&result, 0, sizeof(result));
	result.current = -1;
	airoha_nl_msg_init(&msg, family, AIROHA_XPON_CMD_GET_TCONTS, AIROHA_NL_VERSION, 0);
	rc = airoha_nl_transact(&nl, &msg, tconts_cb, &result);
	airoha_nl_close(&nl);
	if (rc < 0 || !result.seen)
		return read_error(&nl, "GET_TCONTS");

	if (g_json) {
		fputs("{\"tconts\":[", stdout);
		for (i = 0; i < result.count; i++) {
			const struct tcont_record *r = &result.records[i];

			if (i != 0)
				putchar(',');
			printf("{\"tcont\":%" PRIu32 ",\"gem_or_llid\":%" PRIu32
			       ",\"outer_vid\":%" PRIu32 ",\"valid\":%s}",
			       r->tcont, r->gem_or_llid, r->outer_vid,
			       r->valid ? "true" : "false");
		}
		fputs("]}\n", stdout);
	} else {
		printf("T-CONT  GEM/LLID  Outer-VID  Valid\n");
		for (i = 0; i < result.count; i++) {
			const struct tcont_record *r = &result.records[i];

			printf("%6" PRIu32 "  %8" PRIu32 "  %9" PRIu32 "  %s\n",
			       r->tcont, r->gem_or_llid, r->outer_vid,
			       r->valid ? "yes" : "no");
		}
		if (result.count == 0)
			puts("(no T-CONT records reported)");
	}
	return 0;
}

struct bosa_result {
	char vendor[128];
	int32_t temperature_mc;
	uint32_t voltage_mv;
	uint32_t bias_ua;
	uint32_t tx_power_uw;
	uint32_t rx_power_uw;
	uint32_t tx_power_01uw;
	uint32_t rx_power_01uw;
	uint8_t tx_disable;
	int seen;
};

static int xpon_bosa_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
			const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct bosa_result *out = ctx;
	uint32_t raw;
	int rc;

	(void)cmd;
	(void)version;
	if (out->seen)
		return 0;
	rc = get_attr_string(attrs, attrs_len, AIROHA_XPON_A_BOSA_VENDOR, out->vendor,
			     sizeof(out->vendor));
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_TEMPERATURE_MC, &raw);
	if (rc < 0)
		goto fail;
	out->temperature_mc = (int32_t)raw;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_VOLTAGE_MV, &out->voltage_mv);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_BIAS_UA, &out->bias_ua);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_TX_POWER_UW, &out->tx_power_uw);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_RX_POWER_UW, &out->rx_power_uw);
	if (rc < 0)
		goto fail;
	if (get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_TX_POWER_01UW,
			 &out->tx_power_01uw) < 0)
		out->tx_power_01uw = out->tx_power_uw * 10U;
	if (get_attr_u32(attrs, attrs_len, AIROHA_XPON_A_RX_POWER_01UW,
			 &out->rx_power_01uw) < 0)
		out->rx_power_01uw = out->rx_power_uw * 10U;
	rc = get_attr_u8(attrs, attrs_len, AIROHA_XPON_A_TX_DISABLE, &out->tx_disable);
	if (rc < 0)
		goto fail;
	out->seen = 1;
	return 0;
fail:
	airoha_nl_seterror(nl, "GET_BOSA reply missing or malformed attribute");
	return rc;
}

static int cmd_xpon_bosa(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct bosa_result bosa;
	uint16_t family;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_XPON_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_XPON_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&bosa, 0, sizeof(bosa));
	airoha_nl_msg_init(&msg, family, AIROHA_XPON_CMD_GET_BOSA, AIROHA_NL_VERSION, 0);
	rc = airoha_nl_transact(&nl, &msg, xpon_bosa_cb, &bosa);
	airoha_nl_close(&nl);
	if (rc < 0 || !bosa.seen)
		return read_error(&nl, "GET_BOSA");

	if (g_json) {
		fputs("{\"bosa_vendor\":", stdout);
		json_string(bosa.vendor);
		printf(",\"temperature_mc\":%" PRId32 ",\"voltage_mv\":%" PRIu32
		       ",\"bias_ua\":%" PRIu32 ",\"tx_power_uw\":%" PRIu32
		       ",\"rx_power_uw\":%" PRIu32 ",\"tx_power_01uw\":%" PRIu32
		       ",\"rx_power_01uw\":%" PRIu32 ",\"tx_disable\":%s}\n",
		       bosa.temperature_mc, bosa.voltage_mv, bosa.bias_ua,
		       bosa.tx_power_uw, bosa.rx_power_uw,
		       bosa.tx_power_01uw, bosa.rx_power_01uw,
		       bosa.tx_disable ? "true" : "false");
	} else {
		printf("BOSA vendor: %s\n", bosa.vendor[0] != '\0' ? bosa.vendor : "(unknown)");
		printf("Temperature: %.3f C (%" PRId32 " mC)\n",
		       (double)bosa.temperature_mc / 1000.0, bosa.temperature_mc);
		printf("Voltage: %.3f V (%" PRIu32 " mV)\n",
		       (double)bosa.voltage_mv / 1000.0, bosa.voltage_mv);
		printf("Bias current: %.3f mA (%" PRIu32 " uA)\n",
		       (double)bosa.bias_ua / 1000.0, bosa.bias_ua);
		printf("TX power: %.4f mW (%.1f uW)\n",
		       (double)bosa.tx_power_01uw / 10000.0,
		       (double)bosa.tx_power_01uw / 10.0);
		printf("RX power: %.4f mW (%.1f uW)\n",
		       (double)bosa.rx_power_01uw / 10000.0,
		       (double)bosa.rx_power_01uw / 10.0);
		printf("TX disable: %s\n", bosa.tx_disable ? "yes" : "no");
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* PPE overview                                                        */
/* ------------------------------------------------------------------ */

struct ppe_result {
	uint32_t entries;
	uint32_t sram;
	uint32_t dram;
	uint32_t unbind_age;
	uint8_t ppe2_present;
	int seen;
};

static int ppe_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
		  const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct ppe_result *out = ctx;
	int rc;

	(void)cmd;
	(void)version;
	if (out->seen)
		return 0;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_QOS_A_PPE_ENTRIES, &out->entries);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_QOS_A_PPE_SRAM, &out->sram);
	if (rc < 0 && rc != -ENOENT)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_QOS_A_PPE_DRAM, &out->dram);
	if (rc < 0 && rc != -ENOENT)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_QOS_A_PPE_UNBIND_AGE, &out->unbind_age);
	if (rc < 0)
		goto fail;
	rc = get_attr_u8(attrs, attrs_len, AIROHA_QOS_A_PPE2_PRESENT, &out->ppe2_present);
	if (rc < 0)
		goto fail;
	out->seen = 1;
	return 0;
fail:
	airoha_nl_seterror(nl, "GET_PPE_OVERVIEW reply missing or malformed attribute");
	return rc;
}

static int cmd_ppe_overview(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct ppe_result ppe;
	uint32_t sram_cap;
	uint32_t dram_cap;
	uint32_t total_cap;
	uint16_t family;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_QOS_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_QOS_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&ppe, 0, sizeof(ppe));
	airoha_nl_msg_init(&msg, family, AIROHA_QOS_CMD_GET_PPE_OVERVIEW, AIROHA_NL_VERSION, 0);
	rc = airoha_nl_transact(&nl, &msg, ppe_cb, &ppe);
	if (rc == -ENODEV) {
		/* qos family exists but the PPE extension is not bound: report
		 * the documented absent state instead of inventing counters. */
		ppe.seen = 0;
		rc = 0;
	}
	airoha_nl_close(&nl);
	if (rc < 0)
		return read_error(&nl, "GET_PPE_OVERVIEW");

	sram_cap = (ppe.seen && ppe.ppe2_present) ?
		   (SOC_PPE_SRAM_ENTRIES_PER_PPE * 2U) :
		   SOC_PPE_SRAM_ENTRIES_PER_PPE;
	dram_cap = SOC_PPE_DRAM_ENTRIES;
	total_cap = sram_cap + dram_cap;

	if (g_json) {
		printf("{\"ppe1_present\":%s,\"ppe2_present\":%s,\"entries\":%" PRIu32
		       ",\"sram_used\":%" PRIu32 ",\"dram_used\":%" PRIu32
		       ",\"sram_entries\":%" PRIu32 ",\"dram_entries\":%" PRIu32
		       ",\"total_entries\":%" PRIu32 ",\"unbind_age\":%" PRIu32 "}\n",
		       ppe.seen ? "true" : "false",
		       (ppe.seen && ppe.ppe2_present) ? "true" : "false",
		       ppe.entries, ppe.sram, ppe.dram,
		       sram_cap, dram_cap, total_cap, ppe.unbind_age);
	} else {
		puts("PPE overview");
		printf("  PPE1: %s\n", ppe.seen ? "present" : "absent");
		printf("  PPE2: %s\n", (ppe.seen && ppe.ppe2_present) ? "present" : "absent");
		printf("  Used entries: %" PRIu32 "\n", ppe.entries);
		printf("  SRAM used / capacity: %" PRIu32 " / %" PRIu32 " entries\n",
		       ppe.sram, sram_cap);
		printf("  DRAM used / capacity: %" PRIu32 " / %" PRIu32 " entries\n",
		       ppe.dram, dram_cap);
		printf("  Total table capacity: %" PRIu32 " entries (%s)\n",
		       total_cap,
		       (ppe.seen && ppe.ppe2_present) ?
		       "Dual-PPE 16K SRAM + 16K DRAM" :
		       "Single-PPE 8K SRAM + 16K DRAM");
		printf("  Unbind age: %" PRIu32 " s\n", ppe.unbind_age);
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* IFC 64-slot MIB counters                                            */
/* ------------------------------------------------------------------ */

struct ifc_counter {
	uint32_t slot;
	uint64_t packets;
	uint64_t bytes;
	uint64_t hits;
	uint8_t seen;
};

struct ifc_result {
	struct ifc_counter counters[AIROHA_NL_IFC_SLOTS];
	int seen;
};

static int ifc_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
		  const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct ifc_result *out = ctx;
	struct airoha_nl_attr attr;
	uint32_t slot;
	uint64_t packets = 0, bytes = 0, hits = 0;
	int rc;

	(void)cmd;
	(void)version;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_QOS_A_SLOT, &slot);
	if (rc < 0 || slot >= ARRAY_SIZE(out->counters))
		goto fail;
	rc = get_attr_u64(attrs, attrs_len, AIROHA_QOS_A_PACKETS, &packets);
	if (rc < 0)
		goto fail;
	rc = get_attr_u64(attrs, attrs_len, AIROHA_QOS_A_BYTES, &bytes);
	if (rc < 0)
		goto fail;
	if (airoha_nl_attr_find(attrs, attrs_len, AIROHA_QOS_A_HITS, &attr) > 0) {
		rc = airoha_nl_attr_get_u64(&attr, &hits);
		if (rc < 0)
			goto fail;
	}
	out->counters[slot].slot = slot;
	out->counters[slot].packets = packets;
	out->counters[slot].bytes = bytes;
	out->counters[slot].hits = hits;
	out->counters[slot].seen = 1;
	out->seen = 1;
	return 0;
fail:
	airoha_nl_seterror(nl, "GET_IFC_COUNTERS record missing or malformed attribute");
	return rc < 0 ? rc : -EPROTO;
}

static int cmd_ifc_counters(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct ifc_result result;
	uint16_t family;
	size_t i;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_QOS_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_QOS_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&result, 0, sizeof(result));
	for (i = 0; i < ARRAY_SIZE(result.counters); i++)
		result.counters[i].slot = (uint32_t)i;
	airoha_nl_msg_init(&msg, family, AIROHA_QOS_CMD_GET_IFC_COUNTERS,
			   AIROHA_NL_VERSION, NLM_F_DUMP);
	rc = airoha_nl_transact(&nl, &msg, ifc_cb, &result);
	airoha_nl_close(&nl);
	if (rc < 0 || !result.seen)
		return read_error(&nl, "GET_IFC_COUNTERS");

	if (g_json) {
		fputs("{\"counters\":[", stdout);
		for (i = 0; i < AIROHA_NL_IFC_SLOTS; i++) {
			const struct ifc_counter *c = &result.counters[i];

			if (i != 0)
				putchar(',');
			printf("{\"slot\":%" PRIu32 ",\"packets\":%" PRIu64
			       ",\"bytes\":%" PRIu64 ",\"hits\":%" PRIu64 "}",
			       c->slot, c->packets, c->bytes, c->hits);
		}
		fputs("]}\n", stdout);
	} else {
		puts("IFC slot counters");
		printf("%4s  %14s  %16s  %10s\n", "Slot", "Packets", "Bytes", "Hits");
		for (i = 0; i < AIROHA_NL_IFC_SLOTS; i++) {
			const struct ifc_counter *c = &result.counters[i];

			printf("%4" PRIu32 "  %14" PRIu64 "  %16" PRIu64 "  %10" PRIu64 "\n",
			       c->slot, c->packets, c->bytes, c->hits);
		}
		printf("Reported slots: %d / %u\n", result.seen ? AIROHA_NL_IFC_SLOTS : 0,
		       AIROHA_NL_IFC_SLOTS);
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* QDMA 32 x 8 queues                                                  */
/* ------------------------------------------------------------------ */

struct qdma_record {
	uint32_t channel;
	uint32_t queue;
	uint64_t packets;
	uint64_t bytes;
	uint8_t active;
	uint8_t seen;
};

struct qdma_result {
	struct qdma_record records[AIROHA_NL_QDMA_CHANNELS * AIROHA_NL_QDMA_QUEUES_PER_CHANNEL];
	int seen;
};

static int qdma_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
		   const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct qdma_result *out = ctx;
	uint32_t channel, queue;
	uint64_t packets = 0, bytes = 0;
	uint8_t active = 0;
	unsigned int index;
	int rc;

	(void)cmd;
	(void)version;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_QOS_A_CHANNEL, &channel);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_QOS_A_QUEUE, &queue);
	if (rc < 0)
		goto fail;
	if (channel >= AIROHA_NL_QDMA_CHANNELS ||
	    queue >= AIROHA_NL_QDMA_QUEUES_PER_CHANNEL)
		goto fail;
	if (get_attr_u64(attrs, attrs_len, AIROHA_QOS_A_PACKETS, &packets) < 0)
		packets = 0;
	if (get_attr_u64(attrs, attrs_len, AIROHA_QOS_A_BYTES, &bytes) < 0)
		bytes = 0;
	if (get_attr_u8(attrs, attrs_len, AIROHA_QOS_A_ACTIVE, &active) < 0)
		active = 0;
	index = channel * AIROHA_NL_QDMA_QUEUES_PER_CHANNEL + queue;
	out->records[index].channel = channel;
	out->records[index].queue = queue;
	out->records[index].packets = packets;
	out->records[index].bytes = bytes;
	out->records[index].active = active;
	out->records[index].seen = 1;
	out->seen = 1;
	return 0;
fail:
	airoha_nl_seterror(nl, "GET_QUEUE_STATS record missing or malformed attribute");
	return rc < 0 ? rc : -EPROTO;
}

static int cmd_qdma_queues(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct qdma_result result;
	uint16_t family;
	unsigned int ch, q;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_QOS_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_QOS_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&result, 0, sizeof(result));
	for (ch = 0; ch < AIROHA_NL_QDMA_CHANNELS; ch++) {
		for (q = 0; q < AIROHA_NL_QDMA_QUEUES_PER_CHANNEL; q++) {
			unsigned int idx = ch * AIROHA_NL_QDMA_QUEUES_PER_CHANNEL + q;

			result.records[idx].channel = ch;
			result.records[idx].queue = q;
		}
	}
	airoha_nl_msg_init(&msg, family, AIROHA_QOS_CMD_GET_QUEUE_STATS, AIROHA_NL_VERSION, 0);
	rc = airoha_nl_transact(&nl, &msg, qdma_cb, &result);
	if (rc == -EOPNOTSUPP) {
		/* Some revisions expose this as a dumpit handler. */
		memset(&result, 0, sizeof(result));
		for (ch = 0; ch < AIROHA_NL_QDMA_CHANNELS; ch++) {
			for (q = 0; q < AIROHA_NL_QDMA_QUEUES_PER_CHANNEL; q++) {
				unsigned int idx = ch * AIROHA_NL_QDMA_QUEUES_PER_CHANNEL + q;

				result.records[idx].channel = ch;
				result.records[idx].queue = q;
			}
		}
		airoha_nl_msg_init(&msg, family, AIROHA_QOS_CMD_GET_QUEUE_STATS,
				   AIROHA_NL_VERSION, NLM_F_DUMP);
		rc = airoha_nl_transact(&nl, &msg, qdma_cb, &result);
	}
	airoha_nl_close(&nl);
	if (rc < 0)
		return read_error(&nl, "GET_QUEUE_STATS");
	if (!result.seen) {
		fprintf(stderr, "airoha-soc-ctl: GET_QUEUE_STATS returned no records\n");
		return 1;
	}

	if (g_json) {
		fputs("{\"queues\":[", stdout);
		for (ch = 0; ch < AIROHA_NL_QDMA_CHANNELS; ch++) {
			for (q = 0; q < AIROHA_NL_QDMA_QUEUES_PER_CHANNEL; q++) {
				const struct qdma_record *r =
					&result.records[ch * AIROHA_NL_QDMA_QUEUES_PER_CHANNEL + q];
				unsigned int idx = ch * AIROHA_NL_QDMA_QUEUES_PER_CHANNEL + q;

				if (idx != 0)
					putchar(',');
				printf("{\"channel\":%" PRIu32 ",\"queue\":%" PRIu32
				       ",\"packets\":%" PRIu64 ",\"bytes\":%" PRIu64
				       ",\"active\":%s}",
				       r->channel, r->queue, r->packets, r->bytes,
				       r->active ? "true" : "false");
			}
		}
		fputs("]}\n", stdout);
	} else {
		puts("QDMA queue packet counts (32 channels x 8 queues)");
		printf("%5s", "chan");
		for (q = 0; q < AIROHA_NL_QDMA_QUEUES_PER_CHANNEL; q++)
			printf(" %14s", "Q");
		putchar('\n');
		printf("%5s", "");
		for (q = 0; q < AIROHA_NL_QDMA_QUEUES_PER_CHANNEL; q++)
			printf(" %14u", q);
		putchar('\n');
		for (ch = 0; ch < AIROHA_NL_QDMA_CHANNELS; ch++) {
			printf("%5u", ch);
			for (q = 0; q < AIROHA_NL_QDMA_QUEUES_PER_CHANNEL; q++) {
				const struct qdma_record *r =
					&result.records[ch * AIROHA_NL_QDMA_QUEUES_PER_CHANNEL + q];

				printf(" %14" PRIu64, r->packets);
			}
			putchar('\n');
		}
		puts("\nQDMA queue byte counts");
		printf("%5s", "chan");
		for (q = 0; q < AIROHA_NL_QDMA_QUEUES_PER_CHANNEL; q++)
			printf(" %14s", "Q");
		putchar('\n');
		printf("%5s", "");
		for (q = 0; q < AIROHA_NL_QDMA_QUEUES_PER_CHANNEL; q++)
			printf(" %14u", q);
		putchar('\n');
		for (ch = 0; ch < AIROHA_NL_QDMA_CHANNELS; ch++) {
			printf("%5u", ch);
			for (q = 0; q < AIROHA_NL_QDMA_QUEUES_PER_CHANNEL; q++) {
				const struct qdma_record *r =
					&result.records[ch * AIROHA_NL_QDMA_QUEUES_PER_CHANNEL + q];

				printf(" %14" PRIu64, r->bytes);
			}
			putchar('\n');
		}
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* NPU status                                                          */
/* ------------------------------------------------------------------ */

struct npu_hart {
	uint32_t hart;
	uint32_t role;
	uint32_t heartbeat;
	uint32_t faults;
	uint32_t busy_pct_x10;
	uint8_t online;
	uint8_t clock_on;
	char app[64];
};

struct npu_result {
	struct npu_hart harts[AIROHA_NL_NPU_HARTS];
	size_t count;
	uint32_t ready_magic;
	int have_magic;
	uint32_t wifi_profile;
	int have_wifi_profile;
	uint32_t firmware_bytes;
	int have_fw_bytes;
	uint64_t mailbox_timeouts;
	int have_timeouts;
};

static int npu_hart_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
		       const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct npu_result *out = ctx;
	struct npu_hart *h;
	uint32_t bp = 0;
	int rc;

	(void)cmd;
	(void)version;
	if (out->count >= ARRAY_SIZE(out->harts)) {
		airoha_nl_seterror(nl, "more than eight NPU hart records");
		return -EOVERFLOW;
	}
	h = &out->harts[out->count];
	rc = get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_HART, &h->hart);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_ROLE, &h->role);
	if (rc < 0)
		goto fail;
	rc = get_attr_u8(attrs, attrs_len, AIROHA_NPU_A_ONLINE, &h->online);
	if (rc < 0)
		goto fail;
	rc = get_attr_u8(attrs, attrs_len, AIROHA_NPU_A_CLOCK_ON, &h->clock_on);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_HEARTBEAT, &h->heartbeat);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_FAULTS, &h->faults);
	if (rc < 0)
		goto fail;
	if (get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_BUSY_PCT_X10, &bp) == 0)
		h->busy_pct_x10 = bp > 1000U ? 1000U : bp;
	else
		h->busy_pct_x10 = 0;
	out->count++;
	return 0;
fail:
	airoha_nl_seterror(nl, "GET_HARTS record missing or malformed attribute");
	return rc;
}

static int npu_mailbox_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
			  const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct npu_result *out = ctx;
	uint32_t magic, fw_bytes;
	uint64_t timeouts;
	int rc;

	(void)cmd;
	(void)version;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_READY_MAGIC, &magic);
	if (rc < 0) {
		airoha_nl_seterror(nl, "GET_MAILBOX_STATS reply missing READY_MAGIC");
		return rc;
	}
	out->ready_magic = magic;
	out->have_magic = 1;
	if (get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_WIFI_PROFILE, &magic) == 0) {
		out->wifi_profile = magic;
		out->have_wifi_profile = 1;
	}
	if (get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_FIRMWARE_BYTES, &fw_bytes) == 0) {
		out->firmware_bytes = fw_bytes;
		out->have_fw_bytes = 1;
	}
	if (get_attr_u64(attrs, attrs_len, AIROHA_NPU_A_MAILBOX_TIMEOUTS, &timeouts) == 0) {
		out->mailbox_timeouts = timeouts;
		out->have_timeouts = 1;
	}
	return 0;
}

static int npu_plugin_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
			 const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct npu_result *out = ctx;
	char name[64];
	uint32_t hart;
	size_t i;
	int rc;

	(void)cmd;
	(void)version;
	rc = get_attr_string(attrs, attrs_len, AIROHA_NPU_A_APP_NAME, name, sizeof(name));
	if (rc < 0)
		return 0;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_HART, &hart);
	if (rc < 0 || hart >= ARRAY_SIZE(out->harts))
		return 0;
	for (i = 0; i < out->count; i++) {
		if (out->harts[i].hart == hart) {
			snprintf(out->harts[i].app, sizeof(out->harts[i].app), "%.63s", name);
			break;
		}
	}
	(void)nl;
	return 0;
}

static int cmd_npu_status(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct npu_result result;
	uint16_t family;
	size_t i;
	int rc;
	bool npu_present = true;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_NPU_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_NPU_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&result, 0, sizeof(result));

	airoha_nl_msg_init(&msg, family, AIROHA_NPU_CMD_GET_HARTS, AIROHA_NL_VERSION, NLM_F_DUMP);
	rc = airoha_nl_transact(&nl, &msg, npu_hart_cb, &result);
	if (rc == -ENODEV) {
		npu_present = false;
		result.count = 0;
		rc = 0;
	} else if (rc < 0) {
		read_error(&nl, "GET_HARTS");
		airoha_nl_close(&nl);
		return 1;
	}
	if (npu_present) {
		airoha_nl_msg_init(&msg, family, AIROHA_NPU_CMD_GET_MAILBOX_STATS,
				   AIROHA_NL_VERSION, 0);
		rc = airoha_nl_transact(&nl, &msg, npu_mailbox_cb, &result);
		if (rc == -ENODEV) {
			npu_present = false;
			result.ready_magic = 0;
			result.count = 0;
			rc = 0;
		} else if (rc < 0 || !result.have_magic) {
			read_error(&nl, "GET_MAILBOX_STATS");
			airoha_nl_close(&nl);
			return 1;
		}
	}
	if (npu_present) {
		/* Plugin assignment is supplementary: the hart list remains valid
		 * if the plugin query is unsupported by an older kernel. */
		airoha_nl_msg_init(&msg, family, AIROHA_NPU_CMD_GET_PLUGINS,
				   AIROHA_NL_VERSION, NLM_F_DUMP);
		(void)airoha_nl_transact(&nl, &msg, npu_plugin_cb, &result);
	}
	airoha_nl_close(&nl);

	if (g_json) {
		printf("{\"ready_magic\":%" PRIu32, result.ready_magic);
		if (result.have_wifi_profile)
			printf(",\"wifi_profile\":%" PRIu32, result.wifi_profile);
		else
			printf(",\"wifi_profile\":null");
		if (result.have_fw_bytes)
			printf(",\"firmware_bytes\":%" PRIu32, result.firmware_bytes);
		else
			printf(",\"firmware_bytes\":null");
		if (result.have_timeouts)
			printf(",\"mailbox_timeouts\":%" PRIu64, result.mailbox_timeouts);
		else
			printf(",\"mailbox_timeouts\":null");
		fputs(",\"harts\":[", stdout);
		for (i = 0; i < result.count; i++) {
			const struct npu_hart *h = &result.harts[i];

			if (i != 0)
				putchar(',');
			printf("{\"hart\":%" PRIu32 ",\"online\":%s,\"clock_on\":%s"
			       ",\"heartbeat\":%" PRIu32 ",\"busy_pct_x10\":%" PRIu32
			       ",\"util_pct\":%" PRIu32 ".%" PRIu32
			       ",\"role\":%" PRIu32 ",\"faults\":%" PRIu32 ",\"app\":",
			       h->hart, h->online ? "true" : "false",
			       h->clock_on ? "true" : "false", h->heartbeat,
			       h->busy_pct_x10,
			       h->busy_pct_x10 / 10U, h->busy_pct_x10 % 10U,
			       h->role, h->faults);
			json_string(h->app);
			putchar('}');
		}
		fputs("]}\n", stdout);
	} else {
		if (!npu_present)
			puts("NPU: absent (no active harts)");
		printf("NPU firmware ready magic: 0x%08" PRIx32 " (%" PRIu32 ")\n",
		       result.ready_magic, result.ready_magic);
		if (result.have_fw_bytes)
			printf("NPU firmware size: %" PRIu32 " bytes\n", result.firmware_bytes);
		else
			puts("NPU firmware size: unknown");
		if (result.have_timeouts)
			printf("NPU mailbox timeouts: %" PRIu64 "\n", result.mailbox_timeouts);
		else
			puts("NPU mailbox timeouts: unknown");
		printf("%4s  %-12s  %6s  %8s  %10s  %8s  %8s  %s\n",
		       "Hart", "Role", "Online", "Clock", "Heartbeat", "Load", "Faults", "App");
		for (i = 0; i < result.count; i++) {
			const struct npu_hart *h = &result.harts[i];

			printf("%4" PRIu32 "  %-12s  %6s  %8s  %10" PRIu32
			       "  %5" PRIu32 ".%" PRIu32 "%%  %8" PRIu32 "  %s\n",
			       h->hart, npu_role_name(h->role),
			       h->online ? "yes" : "no", h->clock_on ? "on" : "off",
			       h->heartbeat,
			       h->busy_pct_x10 / 10U, h->busy_pct_x10 % 10U,
			       h->faults,
			       h->app[0] != '\0' ? h->app : "-");
		}
		if (result.count == 0)
			puts("(no active NPU harts)");
	}
	return 0;
}

struct npu_app_stat {
	uint32_t hart;
	uint32_t role;
	uint32_t state;
	uint64_t processed;
	uint64_t secondary;
	uint64_t drops;
	uint32_t aux[6];
	char app[AIROHA_NL_MAX_APP_NAME_LEN];
};

struct npu_app_stats_result {
	struct npu_app_stat apps[AIROHA_NL_NPU_HARTS];
	size_t count;
};

static int npu_app_stats_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
			    const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct npu_app_stats_result *out = ctx;
	struct npu_app_stat *a;
	int rc;

	(void)cmd;
	(void)version;
	if (out->count >= ARRAY_SIZE(out->apps)) {
		airoha_nl_seterror(nl, "more than eight NPU app-stat records");
		return -EOVERFLOW;
	}
	a = &out->apps[out->count];
	memset(a, 0, sizeof(*a));
	rc = get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_HART, &a->hart);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_ROLE, &a->role);
	if (rc < 0)
		goto fail;
	rc = get_attr_string(attrs, attrs_len, AIROHA_NPU_A_APP_NAME,
			     a->app, sizeof(a->app));
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_APP_STATE, &a->state);
	if (rc < 0)
		goto fail;
	(void)get_attr_u64(attrs, attrs_len, AIROHA_NPU_A_STAT_PROCESSED, &a->processed);
	(void)get_attr_u64(attrs, attrs_len, AIROHA_NPU_A_STAT_SECONDARY, &a->secondary);
	(void)get_attr_u64(attrs, attrs_len, AIROHA_NPU_A_STAT_DROPS, &a->drops);
	(void)get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_STAT_AUX0, &a->aux[0]);
	(void)get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_STAT_AUX1, &a->aux[1]);
	(void)get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_STAT_AUX2, &a->aux[2]);
	(void)get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_STAT_AUX3, &a->aux[3]);
	(void)get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_STAT_AUX4, &a->aux[4]);
	(void)get_attr_u32(attrs, attrs_len, AIROHA_NPU_A_STAT_AUX5, &a->aux[5]);
	out->count++;
	return 0;
fail:
	airoha_nl_seterror(nl, "GET_APP_STATS record missing or malformed attribute");
	return rc;
}

static void format_npu_app_detail(const struct npu_app_stat *a,
				  char *buf, size_t cap)
{
	switch (a->role) {
	case AIROHA_NPU_ROLE_DPI:
		snprintf(buf, cap,
			 "sni=%" PRIu32 " http=%" PRIu32 " bt=%" PRIu32
			 " rules=%" PRIu32 " audit_ev=%" PRIu32 " buckets=%" PRIu32,
			 a->aux[0], a->aux[1], a->aux[2],
			 a->aux[3], a->aux[4], a->aux[5]);
		break;
	case AIROHA_NPU_ROLE_SQM:
	case AIROHA_NPU_ROLE_SQM_DL:
		snprintf(buf, cap,
			 "dir=%s qlen=%" PRIu32 " aqm=%" PRIu32 " flows=%" PRIu32
			 " deq=%" PRIu32 " ring_drop=%" PRIu32,
			 a->aux[3] ? "dl" : "ul",
			 a->aux[0], a->aux[1], a->aux[2],
			 a->aux[4], a->aux[5]);
		break;
	case AIROHA_NPU_ROLE_TUNNEL:
	case AIROHA_NPU_ROLE_TUNNEL_DECAP:
		snprintf(buf, cap,
			 "dir=%s encap=%" PRIu32 " decap=%" PRIu32
			 " mtu=%" PRIu32 " fmt=%" PRIu32 " room=%" PRIu32,
			 a->aux[5] ? "decap" : "encap",
			 a->aux[0], a->aux[1], a->aux[2],
			 a->aux[3], a->aux[4]);
		break;
	case AIROHA_NPU_ROLE_M2U:
		snprintf(buf, cap,
			 "enabled=%" PRIu32 " seq=%" PRIu32
			 " nobuf=%" PRIu32 " ring=%" PRIu32,
			 a->aux[0], a->aux[1], a->aux[2], a->aux[3]);
		break;
	case AIROHA_NPU_ROLE_DBA:
		snprintf(buf, cap,
			 "demand=%" PRIu32 " grant=%" PRIu32
			 " lmg_free=%" PRIu32 " flags=0x%" PRIx32 " seq=%" PRIu32,
			 a->aux[0], a->aux[1], a->aux[2],
			 a->aux[3], a->aux[4]);
		break;
	default:
		snprintf(buf, cap,
			 "aux=%" PRIu32 ",%" PRIu32 ",%" PRIu32
			 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32,
			 a->aux[0], a->aux[1], a->aux[2],
			 a->aux[3], a->aux[4], a->aux[5]);
		break;
	}
}

static int cmd_npu_app_stats(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct npu_app_stats_result result;
	uint16_t family;
	size_t i;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_NPU_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_NPU_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&result, 0, sizeof(result));
	airoha_nl_msg_init(&msg, family, AIROHA_NPU_CMD_GET_APP_STATS,
			   AIROHA_NL_VERSION, NLM_F_DUMP);
	rc = airoha_nl_transact(&nl, &msg, npu_app_stats_cb, &result);
	airoha_nl_close(&nl);
	if (rc == -ENODEV) {
		result.count = 0;
		rc = 0;
	} else if (rc < 0) {
		return read_error(&nl, "GET_APP_STATS");
	}

	if (g_json) {
		fputs("{\"apps\":[", stdout);
		for (i = 0; i < result.count; i++) {
			const struct npu_app_stat *a = &result.apps[i];

			if (i != 0)
				putchar(',');
			printf("{\"hart\":%" PRIu32 ",\"role\":%" PRIu32
			       ",\"role_name\":",
			       a->hart, a->role);
			json_string(npu_role_name(a->role));
			fputs(",\"app\":", stdout);
			json_string(a->app);
			printf(",\"state\":%" PRIu32 ",\"processed\":%" PRIu64
			       ",\"secondary\":%" PRIu64 ",\"drops\":%" PRIu64
			       ",\"aux0\":%" PRIu32 ",\"aux1\":%" PRIu32
			       ",\"aux2\":%" PRIu32 ",\"aux3\":%" PRIu32
			       ",\"aux4\":%" PRIu32 ",\"aux5\":%" PRIu32 "}",
			       a->state, a->processed, a->secondary, a->drops,
			       a->aux[0], a->aux[1], a->aux[2],
			       a->aux[3], a->aux[4], a->aux[5]);
		}
		fputs("]}\n", stdout);
	} else {
		printf("%4s  %-12s  %-12s  %-5s  %10s  %10s  %8s  %s\n",
		       "Hart", "Role", "App", "State",
		       "Processed", "Secondary", "Drops", "Detail");
		for (i = 0; i < result.count; i++) {
			const struct npu_app_stat *a = &result.apps[i];
			const char *state_str = (a->state == 1) ? "ok" :
						(a->state == 2) ? "err" : "idle";
			char detail[160];

			format_npu_app_detail(a, detail, sizeof(detail));
			printf("%4" PRIu32 "  %-12s  %-12s  %-5s  %10" PRIu64
			       "  %10" PRIu64 "  %8" PRIu64 "  %s\n",
			       a->hart, npu_role_name(a->role), a->app,
			       state_str, a->processed, a->secondary,
			       a->drops, detail);
		}
		if (result.count == 0)
			puts("(no active NPU offload apps)");
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* FE status                                                           */
/* ------------------------------------------------------------------ */

struct fe_result {
	uint32_t p2_iq_pcnt;
	uint32_t total_iq_pcnt;
	uint32_t gdma2_rx_ok;
	uint32_t gdma2_rx_drop;
	uint32_t qdma0_free_dscp;
	uint32_t qdma1_free_dscp;
	int seen;
};

static int fe_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
		 const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct fe_result *out = ctx;
	int rc;

	(void)cmd;
	(void)version;
	if (out->seen)
		return 0;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_SOC_A_P2_IQ_PCNT, &out->p2_iq_pcnt);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_SOC_A_TOTAL_IQ_PCNT, &out->total_iq_pcnt);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_SOC_A_GDMA2_RX_OK, &out->gdma2_rx_ok);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_SOC_A_GDMA2_RX_DROP, &out->gdma2_rx_drop);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_SOC_A_QDMA0_FREE_DSCP, &out->qdma0_free_dscp);
	if (rc < 0)
		goto fail;
	rc = get_attr_u32(attrs, attrs_len, AIROHA_SOC_A_QDMA1_FREE_DSCP, &out->qdma1_free_dscp);
	if (rc < 0)
		goto fail;
	out->seen = 1;
	return 0;
fail:
	airoha_nl_seterror(nl, "GET_FE_STATUS reply missing or malformed attribute");
	return rc;
}

static int cmd_fe_status(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct fe_result fe;
	uint16_t family;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_SOC_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_SOC_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&fe, 0, sizeof(fe));
	airoha_nl_msg_init(&msg, family, AIROHA_SOC_CMD_GET_FE_STATUS, AIROHA_NL_VERSION, 0);
	rc = airoha_nl_transact(&nl, &msg, fe_cb, &fe);
	airoha_nl_close(&nl);
	if (rc < 0 || !fe.seen)
		return read_error(&nl, "GET_FE_STATUS");

	if (g_json) {
		printf("{\"p2_iq_pcnt\":%" PRIu32 ",\"total_iq_pcnt\":%" PRIu32
		       ",\"gdma2_rx_ok\":%" PRIu32 ",\"gdma2_rx_drop\":%" PRIu32
		       ",\"qdma0_free_dscp\":%" PRIu32 ",\"qdma1_free_dscp\":%" PRIu32 "}\n",
		       fe.p2_iq_pcnt, fe.total_iq_pcnt, fe.gdma2_rx_ok, fe.gdma2_rx_drop,
		       fe.qdma0_free_dscp, fe.qdma1_free_dscp);
	} else {
		puts("Frame-engine status");
		printf("  GDM2 Port2 IQ count: %" PRIu32 "\n", fe.p2_iq_pcnt);
		printf("  Total IQ count: %" PRIu32 "\n", fe.total_iq_pcnt);
		printf("  GDM2 RX ok: %" PRIu32 "\n", fe.gdma2_rx_ok);
		printf("  GDM2 RX drop: %" PRIu32 "\n", fe.gdma2_rx_drop);
		printf("  QDMA0 free descriptors: %" PRIu32 "\n", fe.qdma0_free_dscp);
		printf("  QDMA1 free descriptors: %" PRIu32 "\n", fe.qdma1_free_dscp);
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* PCS                                                                 */
/* ------------------------------------------------------------------ */

struct pcs_port {
	uint32_t port;
	uint32_t speed_mbps;
	uint32_t global_digital_reset_count;
	uint8_t link;
	uint8_t rate_adaptation;
};

struct pcs_result {
	struct pcs_port ports[16];
	size_t count;
	int current;
	int seen;
};

static int pcs_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
		  const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct pcs_result *out = ctx;
	struct airoha_nl_attr attr;
	size_t offset = 0;
	int rc;

	(void)cmd;
	(void)version;
	out->current = -1;
	while ((rc = airoha_nl_attr_next(attrs, attrs_len, &attr, &offset)) > 0) {
		switch (attr.type) {
		case AIROHA_SOC_A_PCS_PORT:
			if (out->count >= ARRAY_SIZE(out->ports)) {
				airoha_nl_seterror(nl, "too many PCS port records");
				return -EOVERFLOW;
			}
			out->current = (int)out->count++;
			rc = airoha_nl_attr_get_u32(&attr, &out->ports[out->current].port);
			break;
		case AIROHA_SOC_A_PCS_LINK:
			if (out->current < 0)
				goto malformed;
			rc = airoha_nl_attr_get_u8(&attr, &out->ports[out->current].link);
			break;
		case AIROHA_SOC_A_PCS_SPEED_MBPS:
			if (out->current < 0)
				goto malformed;
			rc = airoha_nl_attr_get_u32(&attr, &out->ports[out->current].speed_mbps);
			break;
		case AIROHA_SOC_A_RATE_ADAPTATION:
			if (out->current < 0)
				goto malformed;
			rc = airoha_nl_attr_get_u8(&attr, &out->ports[out->current].rate_adaptation);
			break;
		case AIROHA_SOC_A_GLOBAL_DIGITAL_RESET_COUNT:
			if (out->current < 0)
				goto malformed;
			rc = airoha_nl_attr_get_u32(&attr,
						    &out->ports[out->current].global_digital_reset_count);
			break;
		default:
			rc = 0;
			break;
		}
		if (rc < 0)
			goto malformed;
	}
	if (rc < 0)
		goto malformed;
	out->seen = 1;
	return 0;
malformed:
	airoha_nl_seterror(nl, "GET_PCS reply has a malformed attribute group");
	return rc < 0 ? rc : -EPROTO;
}

static int cmd_pcs(void)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	struct pcs_result result;
	uint16_t family;
	size_t i;
	int rc;

	rc = airoha_nl_open(&nl);
	if (rc < 0)
		return read_error(&nl, "netlink open");
	if (airoha_nl_resolve_family(&nl, AIROHA_NL_SOC_FAMILY, &family) < 0) {
		read_error(&nl, "resolve " AIROHA_NL_SOC_FAMILY);
		airoha_nl_close(&nl);
		return 1;
	}
	memset(&result, 0, sizeof(result));
	result.current = -1;
	airoha_nl_msg_init(&msg, family, AIROHA_SOC_CMD_GET_PCS, AIROHA_NL_VERSION, 0);
	rc = airoha_nl_transact(&nl, &msg, pcs_cb, &result);
	if (rc == -ENODEV) {
		result.count = 0;
		result.seen = 1;
	} else if (rc == -EOPNOTSUPP) {
		/* A multi-port PCS handler is a dumpit in some implementations. */
		memset(&result, 0, sizeof(result));
		result.current = -1;
		airoha_nl_msg_init(&msg, family, AIROHA_SOC_CMD_GET_PCS,
				   AIROHA_NL_VERSION, NLM_F_DUMP);
		rc = airoha_nl_transact(&nl, &msg, pcs_cb, &result);
	}
	airoha_nl_close(&nl);
	if (rc < 0 || !result.seen)
		return read_error(&nl, "GET_PCS");

	if (g_json) {
		fputs("{\"ports\":[", stdout);
		for (i = 0; i < result.count; i++) {
			const struct pcs_port *p = &result.ports[i];

			if (i != 0)
				putchar(',');
			printf("{\"port\":%" PRIu32 ",\"link\":%s,\"speed_mbps\":%" PRIu32
			       ",\"rate_adaptation\":%s,\"global_digital_reset_count\":%" PRIu32 "}",
			       p->port, p->link ? "true" : "false", p->speed_mbps,
			       p->rate_adaptation ? "true" : "false",
			       p->global_digital_reset_count);
		}
		fputs("]}\n", stdout);
	} else {
		printf("%4s  %6s  %10s  %8s  %12s\n", "Port", "Link", "Speed", "RateAdap", "GlobalResets");
		for (i = 0; i < result.count; i++) {
			const struct pcs_port *p = &result.ports[i];

			printf("%4" PRIu32 "  %6s  %7" PRIu32 " Mb  %8s  %12" PRIu32 "\n",
			       p->port, p->link ? "up" : "down", p->speed_mbps,
			       p->rate_adaptation ? "yes" : "no",
			       p->global_digital_reset_count);
		}
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* Control commands                                                    */
/* ------------------------------------------------------------------ */

static int open_family(struct airoha_nl *nl, const char *family, uint16_t *id)
{
	int rc = airoha_nl_open(nl);

	if (rc < 0)
		return rc;
	rc = airoha_nl_resolve_family(nl, family, id);
	if (rc < 0)
		return rc;
	return 0;
}

static int cmd_set_mode(int argc, char **argv)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	uint16_t family;
	uint32_t mode;
	int rc;

	if (argc < 4 || !parse_u32(argv[3], &mode) || mode > 6)
		return control_fail("usage: xpon set-mode <0..6>");
	rc = open_family(&nl, AIROHA_NL_XPON_FAMILY, &family);
	if (rc < 0)
		return control_fail("xpon netlink unavailable: %s", airoha_nl_error(&nl));
	airoha_nl_msg_init(&msg, family, AIROHA_XPON_CMD_SET_MODE, AIROHA_NL_VERSION, 0);
	airoha_nl_put_u32(&msg, AIROHA_XPON_A_MODE, mode);
	rc = airoha_nl_transact(&nl, &msg, NULL, NULL);
	if (rc < 0) {
		control_fail("SET_MODE failed: %s", airoha_nl_error(&nl));
		airoha_nl_close(&nl);
		return 1;
	}
	airoha_nl_close(&nl);
	return control_ok();
}

static bool hex_nibble(char c, uint8_t *value)
{
	if (c >= '0' && c <= '9') {
		*value = (uint8_t)(c - '0');
		return true;
	}
	if (c >= 'a' && c <= 'f') {
		*value = (uint8_t)(c - 'a' + 10);
		return true;
	}
	if (c >= 'A' && c <= 'F') {
		*value = (uint8_t)(c - 'A' + 10);
		return true;
	}
	return false;
}

static bool is_clear_keyword(const char *text)
{
	return text[0] == '\0' || strcmp(text, "clear") == 0 ||
	       strcmp(text, "default") == 0;
}

static bool parse_hex_bytes(const char *hex, uint8_t *out, size_t max_bytes,
			    size_t *out_len)
{
	size_t n_nibbles = 0;
	uint8_t hi = 0;
	const char *p;

	for (p = hex; *p != '\0'; p++) {
		uint8_t nib;

		if (*p == ':' || *p == '-')
			continue;
		if (!hex_nibble(*p, &nib))
			return false;
		if ((n_nibbles & 1U) == 0) {
			if (n_nibbles / 2 >= max_bytes)
				return false;
			hi = nib;
		} else {
			out[n_nibbles / 2] = (uint8_t)((hi << 4) | nib);
		}
		n_nibbles++;
	}
	if ((n_nibbles & 1U) != 0)
		return false;
	*out_len = n_nibbles / 2;
	return true;
}

static bool parse_cred_bytes(const char *text, uint8_t *out, size_t max_bytes,
			     size_t *out_len)
{
	memset(out, 0, max_bytes);
	*out_len = 0;
	if (text == NULL)
		return false;
	if (is_clear_keyword(text))
		return true;
	if (strncmp(text, "hex:", 4) == 0)
		return parse_hex_bytes(text + 4, out, max_bytes, out_len);
	if (strncmp(text, "text:", 5) == 0) {
		size_t n = strlen(text + 5);

		if (n > max_bytes)
			return false;
		if (n > 0)
			memcpy(out, text + 5, n);
		*out_len = n;
		return true;
	}
	{
		size_t n = strlen(text);

		if (n > max_bytes)
			return false;
		if (n > 0)
			memcpy(out, text, n);
		*out_len = n;
		return true;
	}
}

static bool parse_serial_value(const char *text,
			       uint8_t out[AIROHA_NL_SERIAL_NUMBER_LEN])
{
	size_t len, i, out_len = 0;

	memset(out, 0, AIROHA_NL_SERIAL_NUMBER_LEN);
	if (text == NULL)
		return false;
	if (is_clear_keyword(text))
		return true;

	len = strlen(text);
	if (len == 12) {
		bool vendor_ok = true;

		for (i = 0; i < 4; i++) {
			unsigned char c = (unsigned char)text[i];

			if (c < 0x21 || c > 0x7e) {
				vendor_ok = false;
				break;
			}
		}
		if (vendor_ok) {
			uint8_t tail[4];
			bool tail_ok = true;

			for (i = 4; i < 12; i++) {
				uint8_t nib;

				if (!hex_nibble(text[i], &nib)) {
					tail_ok = false;
					break;
				}
				if ((i & 1U) == 0)
					tail[(i - 4) / 2] = (uint8_t)(nib << 4);
				else
					tail[(i - 4) / 2] |= nib;
			}
			if (tail_ok) {
				memcpy(out, text, 4);
				memcpy(out + 4, tail, 4);
				return true;
			}
		}
	}

	if (!parse_hex_bytes(text, out, AIROHA_NL_SERIAL_NUMBER_LEN, &out_len) ||
	    out_len != AIROHA_NL_SERIAL_NUMBER_LEN)
		return false;
	return true;
}

static bool parse_mac_value(const char *text, uint8_t out[AIROHA_NL_MAC_LEN])
{
	size_t i;
	bool all_zero = true;

	memset(out, 0, AIROHA_NL_MAC_LEN);
	if (text == NULL)
		return false;
	if (is_clear_keyword(text))
		return true;
	if (strlen(text) != 17)
		return false;
	for (i = 0; i < AIROHA_NL_MAC_LEN; i++) {
		uint8_t hi, lo;

		if (i > 0 && text[i * 3 - 1] != ':' && text[i * 3 - 1] != '-')
			return false;
		if (!hex_nibble(text[i * 3], &hi) ||
		    !hex_nibble(text[i * 3 + 1], &lo))
			return false;
		out[i] = (uint8_t)((hi << 4) | lo);
		if (out[i] != 0)
			all_zero = false;
	}
	if (!all_zero && (out[0] & 0x01U) != 0)
		return false;
	return true;
}

struct auth_file_values {
	char loid[AIROHA_NL_MAX_LOID_LEN + 2];
	char password[AIROHA_NL_MAX_PASSWORD_LEN + 2];
	char ploam_password[128];
	char reg_id_bytes[256];
	char reg_id_u32[64];
	char vendor[AIROHA_NL_MAX_VENDOR_LEN + 2];
	char serial[64];
	char onu_mac[64];
	bool have_loid;
	bool have_password;
	bool have_ploam_password;
	bool have_reg_id_bytes;
	bool have_reg_id_u32;
	bool have_vendor;
	bool have_serial;
	bool have_onu_mac;
};

static int copy_auth_field(char *dst, size_t dst_sz, const char *val, bool *have)
{
	int n = snprintf(dst, dst_sz, "%s", val);

	if (n < 0 || (size_t)n >= dst_sz)
		return -E2BIG;
	*have = true;
	return 0;
}

static int load_auth_file(const char *path, struct auth_file_values *out)
{
	FILE *fp = fopen(path, "r");
	char line[512];
	int rc = 0;

	if (!fp)
		return -errno;
	while (fgets(line, sizeof(line), fp) != NULL) {
		char *eq, *val;
		size_t n = strlen(line);

		if (n > 0 && line[n - 1] != '\n' && !feof(fp)) {
			rc = -E2BIG;
			break;
		}
		while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
			line[--n] = '\0';
		if (line[0] == '\0' || line[0] == '#')
			continue;
		eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq = '\0';
		val = eq + 1;
		if (strcmp(line, "loid") == 0)
			rc = copy_auth_field(out->loid, sizeof(out->loid), val,
					     &out->have_loid);
		else if (strcmp(line, "password") == 0)
			rc = copy_auth_field(out->password, sizeof(out->password),
					     val, &out->have_password);
		else if (strcmp(line, "ploam_password") == 0 ||
			 strcmp(line, "ploam-password") == 0)
			rc = copy_auth_field(out->ploam_password,
					     sizeof(out->ploam_password), val,
					     &out->have_ploam_password);
		else if (strcmp(line, "reg_id") == 0 ||
			 strcmp(line, "reg-id") == 0)
			rc = copy_auth_field(out->reg_id_bytes,
					     sizeof(out->reg_id_bytes), val,
					     &out->have_reg_id_bytes);
		else if (strcmp(line, "reg_id_u32") == 0 ||
			 strcmp(line, "reg-id-u32") == 0)
			rc = copy_auth_field(out->reg_id_u32,
					     sizeof(out->reg_id_u32), val,
					     &out->have_reg_id_u32);
		else if (strcmp(line, "vendor") == 0)
			rc = copy_auth_field(out->vendor, sizeof(out->vendor),
					     val, &out->have_vendor);
		else if (strcmp(line, "sn") == 0 || strcmp(line, "serial") == 0)
			rc = copy_auth_field(out->serial, sizeof(out->serial),
					     val, &out->have_serial);
		else if (strcmp(line, "onu_mac") == 0 ||
			 strcmp(line, "onu-mac") == 0)
			rc = copy_auth_field(out->onu_mac, sizeof(out->onu_mac),
					     val, &out->have_onu_mac);
		if (rc < 0)
			break;
	}
	fclose(fp);
	return rc;
}

static int cmd_set_auth(int argc, char **argv)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	const char *auth_file = option_value(argc, argv, "--auth-file");
	const char *loid = option_value(argc, argv, "--loid");
	const char *password = option_value(argc, argv, "--password");
	const char *ploam_pw_text = option_value(argc, argv, "--ploam-password");
	const char *reg_id_text = option_value(argc, argv, "--reg-id");
	const char *reg_u32_text = option_value(argc, argv, "--reg-id-u32");
	const char *serial_text = option_value(argc, argv, "--sn");
	const char *onu_mac_text = option_value(argc, argv, "--onu-mac");
	const char *vendor = option_value(argc, argv, "--vendor");
	struct auth_file_values fv;
	uint8_t ploam_pw[AIROHA_NL_PLOAM_PASSWORD_LEN];
	size_t ploam_pw_len = 0;
	uint8_t reg_id_bytes[AIROHA_NL_REG_ID_LEN];
	size_t reg_id_len = 0;
	uint8_t serial[AIROHA_NL_SERIAL_NUMBER_LEN];
	uint8_t onu_mac[AIROHA_NL_MAC_LEN];
	uint32_t reg_id_u32 = 0;
	uint16_t family;
	int rc;
	bool any = false;

	memset(&fv, 0, sizeof(fv));
	if (auth_file != NULL) {
		rc = load_auth_file(auth_file, &fv);
		if (rc < 0)
			return control_fail("cannot read --auth-file %s: %s",
					    auth_file, strerror(-rc));
		if (loid == NULL && fv.have_loid)
			loid = fv.loid;
		if (password == NULL && fv.have_password)
			password = fv.password;
		if (ploam_pw_text == NULL && fv.have_ploam_password)
			ploam_pw_text = fv.ploam_password;
		if (reg_id_text == NULL && fv.have_reg_id_bytes)
			reg_id_text = fv.reg_id_bytes;
		if (reg_u32_text == NULL && fv.have_reg_id_u32)
			reg_u32_text = fv.reg_id_u32;
		if (vendor == NULL && fv.have_vendor)
			vendor = fv.vendor;
		if (serial_text == NULL && fv.have_serial)
			serial_text = fv.serial;
		if (onu_mac_text == NULL && fv.have_onu_mac)
			onu_mac_text = fv.onu_mac;
	}

	if (loid != NULL && strlen(loid) > AIROHA_NL_MAX_LOID_LEN)
		return control_fail("--loid is longer than %u bytes", AIROHA_NL_MAX_LOID_LEN);
	if (password != NULL && strlen(password) > AIROHA_NL_MAX_PASSWORD_LEN)
		return control_fail("--password is longer than %u bytes", AIROHA_NL_MAX_PASSWORD_LEN);
	if (vendor != NULL && strlen(vendor) > AIROHA_NL_MAX_VENDOR_LEN)
		return control_fail("--vendor is longer than %u bytes", AIROHA_NL_MAX_VENDOR_LEN);
	if (ploam_pw_text != NULL &&
	    !parse_cred_bytes(ploam_pw_text, ploam_pw, sizeof(ploam_pw),
			      &ploam_pw_len))
		return control_fail("--ploam-password must be empty/clear/default, hex:<0..20 hex digits>, text:<0..10 bytes>, or plain 0..10 bytes");
	if (reg_id_text != NULL &&
	    !parse_cred_bytes(reg_id_text, reg_id_bytes, sizeof(reg_id_bytes),
			      &reg_id_len))
		return control_fail("--reg-id must be empty/clear/default, hex:<0..72 hex digits>, text:<0..36 bytes>, or plain 0..36 bytes");
	if (reg_u32_text != NULL && !parse_u32(reg_u32_text, &reg_id_u32))
		return control_fail("--reg-id-u32 must be an unsigned 32-bit integer");
	if (serial_text != NULL && !parse_serial_value(serial_text, serial))
		return control_fail("--sn must be default/clear, 12-char VENDxxxxxxxx, or 16 hex digits");
	if (onu_mac_text != NULL && !parse_mac_value(onu_mac_text, onu_mac))
		return control_fail("--onu-mac must be a valid unicast MAC (XX:XX:XX:XX:XX:XX) or default/clear/00:00:00:00:00:00");

	rc = open_family(&nl, AIROHA_NL_XPON_FAMILY, &family);
	if (rc < 0)
		return control_fail("xpon netlink unavailable: %s", airoha_nl_error(&nl));
	airoha_nl_msg_init(&msg, family, AIROHA_XPON_CMD_SET_AUTH, AIROHA_NL_VERSION, 0);
	if (loid != NULL) {
		airoha_nl_put_string(&msg, AIROHA_XPON_A_LOID, loid);
		any = true;
	}
	if (password != NULL) {
		airoha_nl_put_string(&msg, AIROHA_XPON_A_PASSWORD, password);
		any = true;
	}
	if (ploam_pw_text != NULL) {
		airoha_nl_put(&msg, AIROHA_XPON_A_PLOAM_PASSWORD, ploam_pw,
			      ploam_pw_len);
		any = true;
	}
	if (reg_id_text != NULL) {
		airoha_nl_put(&msg, AIROHA_XPON_A_REG_ID_BYTES, reg_id_bytes,
			      reg_id_len);
		any = true;
	}
	if (serial_text != NULL) {
		airoha_nl_put(&msg, AIROHA_XPON_A_SERIAL_NUMBER, serial, sizeof(serial));
		any = true;
	}
	if (reg_u32_text != NULL) {
		airoha_nl_put_u32(&msg, AIROHA_XPON_A_REG_ID, reg_id_u32);
		any = true;
	}
	if (vendor != NULL) {
		airoha_nl_put_string(&msg, AIROHA_XPON_A_VENDOR, vendor);
		any = true;
	}
	if (onu_mac_text != NULL) {
		airoha_nl_put(&msg, AIROHA_XPON_A_ONU_MAC, onu_mac, sizeof(onu_mac));
		any = true;
	}
	if (!any) {
		airoha_nl_close(&nl);
		return control_fail("xpon set-auth requires at least one of --auth-file --loid --password --ploam-password --reg-id --reg-id-u32 --sn --onu-mac --vendor");
	}
	rc = airoha_nl_transact(&nl, &msg, NULL, NULL);
	if (rc < 0) {
		control_fail("SET_AUTH failed: %s", airoha_nl_error(&nl));
		airoha_nl_close(&nl);
		return 1;
	}
	airoha_nl_close(&nl);
	return control_ok();
}

static int cmd_set_tx_disable(int argc, char **argv)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	uint16_t family;
	uint8_t disable;
	uint32_t value;
	int rc;

	if (argc < 4 || !parse_u32(argv[3], &value) || value > 1)
		return control_fail("usage: xpon set-tx-disable <0|1>");
	disable = (uint8_t)value;
	rc = open_family(&nl, AIROHA_NL_XPON_FAMILY, &family);
	if (rc < 0)
		return control_fail("xpon netlink unavailable: %s", airoha_nl_error(&nl));
	airoha_nl_msg_init(&msg, family, AIROHA_XPON_CMD_SET_TX_DISABLE, AIROHA_NL_VERSION, 0);
	airoha_nl_put_u8(&msg, AIROHA_XPON_A_TX_DISABLE, disable);
	rc = airoha_nl_transact(&nl, &msg, NULL, NULL);
	if (rc < 0) {
		control_fail("SET_TX_DISABLE failed: %s", airoha_nl_error(&nl));
		airoha_nl_close(&nl);
		return 1;
	}
	airoha_nl_close(&nl);
	return control_ok();
}

static bool parse_hart(const char *text, uint32_t *hart)
{
	uint32_t value;

	if (!parse_u32(text, &value) || value >= AIROHA_NL_NPU_HARTS)
		return false;
	*hart = value;
	return true;
}

static int cmd_npu_set_role(int argc, char **argv)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	uint32_t hart, role;
	uint16_t family;
	int rc;

	if (argc < 5 || !parse_hart(argv[3], &hart) || !role_from_string(argv[4], &role))
		return control_fail("usage: npu set-role <hart 0..7> <role 0..11|name>");
	rc = open_family(&nl, AIROHA_NL_NPU_FAMILY, &family);
	if (rc < 0)
		return control_fail("npu netlink unavailable: %s", airoha_nl_error(&nl));
	airoha_nl_msg_init(&msg, family, AIROHA_NPU_CMD_SET_ROLE, AIROHA_NL_VERSION, 0);
	airoha_nl_put_u32(&msg, AIROHA_NPU_A_HART, hart);
	airoha_nl_put_u32(&msg, AIROHA_NPU_A_ROLE, role);
	rc = airoha_nl_transact(&nl, &msg, NULL, NULL);
	if (rc < 0) {
		control_fail("SET_ROLE failed: %s", airoha_nl_error(&nl));
		airoha_nl_close(&nl);
		return 1;
	}
	airoha_nl_close(&nl);
	return control_ok();
}

static int cmd_npu_reset(int argc, char **argv)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	uint32_t hart;
	uint16_t family;
	int rc;

	if (argc < 4 || !parse_hart(argv[3], &hart))
		return control_fail("usage: npu reset <hart 0..7>");
	rc = open_family(&nl, AIROHA_NL_NPU_FAMILY, &family);
	if (rc < 0)
		return control_fail("npu netlink unavailable: %s", airoha_nl_error(&nl));
	airoha_nl_msg_init(&msg, family, AIROHA_NPU_CMD_RESET_HART, AIROHA_NL_VERSION, 0);
	airoha_nl_put_u32(&msg, AIROHA_NPU_A_HART, hart);
	rc = airoha_nl_transact(&nl, &msg, NULL, NULL);
	if (rc < 0) {
		control_fail("RESET_HART failed: %s", airoha_nl_error(&nl));
		airoha_nl_close(&nl);
		return 1;
	}
	airoha_nl_close(&nl);
	return control_ok();
}

static int cmd_npu_set_power(int argc, char **argv)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	uint32_t hart, value;
	uint16_t family;
	uint8_t on;
	int rc;

	if (argc < 5 || !parse_hart(argv[3], &hart) || !parse_u32(argv[4], &value) || value > 1)
		return control_fail("usage: npu set-power <hart 0..7> <0|1>");
	on = (uint8_t)value;
	rc = open_family(&nl, AIROHA_NL_NPU_FAMILY, &family);
	if (rc < 0)
		return control_fail("npu netlink unavailable: %s", airoha_nl_error(&nl));
	airoha_nl_msg_init(&msg, family, AIROHA_NPU_CMD_SET_POWER, AIROHA_NL_VERSION, 0);
	airoha_nl_put_u32(&msg, AIROHA_NPU_A_HART, hart);
	airoha_nl_put_u8(&msg, AIROHA_NPU_A_CLOCK_ON, on);
	airoha_nl_put_u8(&msg, AIROHA_NPU_A_ONLINE, on);
	rc = airoha_nl_transact(&nl, &msg, NULL, NULL);
	if (rc < 0) {
		control_fail("SET_POWER failed: %s", airoha_nl_error(&nl));
		airoha_nl_close(&nl);
		return 1;
	}
	airoha_nl_close(&nl);
	return control_ok();
}

static int cmd_qos_set_dpi(int argc, char **argv)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	const char *app = option_value(argc, argv, "--app");
	const char *rate_text = option_value(argc, argv, "--rate");
	const char *dscp_text = option_value(argc, argv, "--dscp");
	uint32_t rate, dscp;
	uint16_t family;
	int rc;

	if (app == NULL || rate_text == NULL || dscp_text == NULL)
		return control_fail("usage: qos set-dpi --app NAME --rate KBPS --dscp N");
	if (strlen(app) >= AIROHA_NL_MAX_APP_NAME_LEN)
		return control_fail("--app is too long");
	if (!parse_u32(rate_text, &rate) || !parse_u32(dscp_text, &dscp) || dscp > 63)
		return control_fail("--rate must be a u32 and --dscp must be 0..63");
	rc = open_family(&nl, AIROHA_NL_QOS_FAMILY, &family);
	if (rc < 0)
		return control_fail("qos netlink unavailable: %s", airoha_nl_error(&nl));
	airoha_nl_msg_init(&msg, family, AIROHA_QOS_CMD_ADD_DPI_RULE, AIROHA_NL_VERSION, 0);
	airoha_nl_put_string(&msg, AIROHA_QOS_A_APP_NAME, app);
	airoha_nl_put_u32(&msg, AIROHA_QOS_A_RATE_KBPS, rate);
	airoha_nl_put_u32(&msg, AIROHA_QOS_A_DSCP, dscp);
	rc = airoha_nl_transact(&nl, &msg, NULL, NULL);
	if (rc < 0) {
		control_fail("ADD_DPI_RULE failed: %s", airoha_nl_error(&nl));
		airoha_nl_close(&nl);
		return 1;
	}
	airoha_nl_close(&nl);
	return control_ok();
}

static int cmd_qos_del_dpi(int argc, char **argv)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	const char *app = option_value(argc, argv, "--app");
	uint16_t family;
	int rc;

	if (app == NULL)
		return control_fail("usage: qos del-dpi --app NAME");
	if (strlen(app) >= AIROHA_NL_MAX_APP_NAME_LEN)
		return control_fail("--app is too long");
	rc = open_family(&nl, AIROHA_NL_QOS_FAMILY, &family);
	if (rc < 0)
		return control_fail("qos netlink unavailable: %s", airoha_nl_error(&nl));
	airoha_nl_msg_init(&msg, family, AIROHA_QOS_CMD_DEL_DPI_RULE, AIROHA_NL_VERSION, 0);
	airoha_nl_put_string(&msg, AIROHA_QOS_A_APP_NAME, app);
	rc = airoha_nl_transact(&nl, &msg, NULL, NULL);
	if (rc < 0) {
		control_fail("DEL_DPI_RULE failed: %s", airoha_nl_error(&nl));
		airoha_nl_close(&nl);
		return 1;
	}
	airoha_nl_close(&nl);
	return control_ok();
}

static int cmd_qos_set_wrr(int argc, char **argv)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	const char *channel_text = option_value(argc, argv, "--channel");
	const char *queue_text = option_value(argc, argv, "--queue");
	const char *weight_text = option_value(argc, argv, "--weight");
	uint32_t channel, queue, weight;
	uint16_t family;
	int rc;

	if (channel_text == NULL || queue_text == NULL || weight_text == NULL)
		return control_fail("usage: qos set-wrr --channel CH --queue Q --weight W");
	if (!parse_u32(channel_text, &channel) || channel >= AIROHA_NL_QDMA_CHANNELS ||
	    !parse_u32(queue_text, &queue) || queue >= AIROHA_NL_QDMA_QUEUES_PER_CHANNEL ||
	    !parse_u32(weight_text, &weight) || weight > 0xffff)
		return control_fail("invalid channel/queue/weight (channel 0..31, queue 0..7, weight 0..65535)");
	rc = open_family(&nl, AIROHA_NL_QOS_FAMILY, &family);
	if (rc < 0)
		return control_fail("qos netlink unavailable: %s", airoha_nl_error(&nl));
	airoha_nl_msg_init(&msg, family, AIROHA_QOS_CMD_SET_WRR, AIROHA_NL_VERSION, 0);
	airoha_nl_put_u32(&msg, AIROHA_QOS_A_CHANNEL, channel);
	airoha_nl_put_u32(&msg, AIROHA_QOS_A_QUEUE, queue);
	airoha_nl_put_u32(&msg, AIROHA_QOS_A_WEIGHT, weight);
	rc = airoha_nl_transact(&nl, &msg, NULL, NULL);
	if (rc < 0) {
		control_fail("SET_WRR failed: %s", airoha_nl_error(&nl));
		airoha_nl_close(&nl);
		return 1;
	}
	airoha_nl_close(&nl);
	return control_ok();
}

static int cmd_qos_set_shaper(int argc, char **argv)
{
	struct airoha_nl nl;
	struct airoha_nl_msg msg;
	const char *channel_text = option_value(argc, argv, "--channel");
	const char *queue_text = option_value(argc, argv, "--queue");
	const char *rate_text = option_value(argc, argv, "--rate");
	uint32_t channel, queue;
	uint64_t rate;
	uint16_t family;
	int rc;

	if (channel_text == NULL || queue_text == NULL || rate_text == NULL)
		return control_fail("usage: qos set-shaper --channel CH --queue Q --rate BPS");
	if (!parse_u32(channel_text, &channel) || channel >= AIROHA_NL_QDMA_CHANNELS ||
	    !parse_u32(queue_text, &queue) || queue >= AIROHA_NL_QDMA_QUEUES_PER_CHANNEL ||
	    !parse_u64(rate_text, &rate))
		return control_fail("invalid channel/queue/rate");
	rc = open_family(&nl, AIROHA_NL_QOS_FAMILY, &family);
	if (rc < 0)
		return control_fail("qos netlink unavailable: %s", airoha_nl_error(&nl));
	airoha_nl_msg_init(&msg, family, AIROHA_QOS_CMD_SET_SHAPER, AIROHA_NL_VERSION, 0);
	airoha_nl_put_u32(&msg, AIROHA_QOS_A_CHANNEL, channel);
	airoha_nl_put_u32(&msg, AIROHA_QOS_A_QUEUE, queue);
	airoha_nl_put_u64(&msg, AIROHA_QOS_A_SHAPER_BPS, rate);
	rc = airoha_nl_transact(&nl, &msg, NULL, NULL);
	if (rc < 0) {
		control_fail("SET_SHAPER failed: %s", airoha_nl_error(&nl));
		airoha_nl_close(&nl);
		return 1;
	}
	airoha_nl_close(&nl);
	return control_ok();
}

/* ------------------------------------------------------------------ */

static void usage(FILE *out)
{
	fputs("Usage: airoha-soc-ctl [--json] <command>\n"
	      "\n"
	      "Read commands:\n"
	      "  caps\n"
	      "  xpon state | xpon auth | xpon tconts | xpon bosa\n"
	      "  ppe overview\n"
	      "  ifc counters\n"
	      "  qdma queues\n"
	      "  npu status\n"
	      "  npu app-stats\n"
	      "  fe status\n"
	      "  pcs\n"
	      "\n"
	      "Control commands:\n"
	      "  xpon set-mode <0..6>\n"
	      "  xpon set-auth [--auth-file PATH] [--loid TEXT] [--password TEXT]\n"
	      "                [--ploam-password VAL] [--reg-id VAL] [--reg-id-u32 N]\n"
	      "                [--sn SN] [--onu-mac MAC] [--vendor TEXT]\n"
	      "  xpon set-tx-disable <0|1>\n"
	      "  npu set-role <hart 0..7> <role 0..11|name>\n"
	      "  npu reset <hart>\n"
	      "  npu set-power <hart> <0|1>\n"
	      "  qos set-dpi --app NAME --rate KBPS --dscp N\n"
	      "  qos del-dpi --app NAME\n"
	      "  qos set-wrr --channel CH --queue Q --weight W\n"
	      "  qos set-shaper --channel CH --queue Q --rate BPS\n"
	      "\n"
	      "With --json one JSON object is printed on stdout; errors go to stderr\n"
	      "and yield a non-zero exit status.\n", out);
}

int main(int argc, char **argv)
{
	char **args;
	int n = 0;
	int i;
	int rc;

	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--json") == 0) {
			g_json = true;
			continue;
		}
		if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
			usage(stdout);
			return 0;
		}
		if (strcmp(argv[i], "--version") == 0) {
			puts("airoha-soc-ctl 1.0.0");
			return 0;
		}
	}
	args = calloc((size_t)argc + 1, sizeof(*args));
	if (args == NULL) {
		perror("calloc");
		return 1;
	}
	args[n++] = argv[0];
	for (i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--json") == 0)
			continue;
		args[n++] = argv[i];
	}
	args[n] = NULL;
	if (n < 2) {
		usage(stderr);
		free(args);
		return 2;
	}

	if (strcmp(args[1], "caps") == 0) {
		rc = cmd_caps();
	} else if (strcmp(args[1], "xpon") == 0) {
		if (n < 3) {
			rc = control_fail("missing xpon subcommand");
		} else if (strcmp(args[2], "state") == 0) {
			rc = cmd_xpon_state();
		} else if (strcmp(args[2], "auth") == 0) {
			rc = cmd_xpon_auth();
		} else if (strcmp(args[2], "tconts") == 0) {
			rc = cmd_xpon_tconts();
		} else if (strcmp(args[2], "bosa") == 0) {
			rc = cmd_xpon_bosa();
		} else if (strcmp(args[2], "set-mode") == 0) {
			rc = cmd_set_mode(n, args);
		} else if (strcmp(args[2], "set-auth") == 0) {
			rc = cmd_set_auth(n, args);
		} else if (strcmp(args[2], "set-tx-disable") == 0) {
			rc = cmd_set_tx_disable(n, args);
		} else {
			rc = control_fail("unknown xpon subcommand %s", args[2]);
		}
	} else if (strcmp(args[1], "ppe") == 0) {
		if (n >= 3 && strcmp(args[2], "overview") == 0)
			rc = cmd_ppe_overview();
		else
			rc = control_fail("usage: ppe overview");
	} else if (strcmp(args[1], "ifc") == 0) {
		if (n >= 3 && strcmp(args[2], "counters") == 0)
			rc = cmd_ifc_counters();
		else
			rc = control_fail("usage: ifc counters");
	} else if (strcmp(args[1], "qdma") == 0) {
		if (n >= 3 && strcmp(args[2], "queues") == 0)
			rc = cmd_qdma_queues();
		else
			rc = control_fail("usage: qdma queues");
	} else if (strcmp(args[1], "npu") == 0) {
		if (n < 3)
			rc = control_fail("missing npu subcommand");
		else if (strcmp(args[2], "status") == 0)
			rc = cmd_npu_status();
		else if (strcmp(args[2], "app-stats") == 0)
			rc = cmd_npu_app_stats();
		else if (strcmp(args[2], "set-role") == 0)
			rc = cmd_npu_set_role(n, args);
		else if (strcmp(args[2], "reset") == 0)
			rc = cmd_npu_reset(n, args);
		else if (strcmp(args[2], "set-power") == 0)
			rc = cmd_npu_set_power(n, args);
		else
			rc = control_fail("unknown npu subcommand %s", args[2]);
	} else if (strcmp(args[1], "fe") == 0) {
		if (n >= 3 && strcmp(args[2], "status") == 0)
			rc = cmd_fe_status();
		else
			rc = control_fail("usage: fe status");
	} else if (strcmp(args[1], "pcs") == 0) {
		rc = cmd_pcs();
	} else if (strcmp(args[1], "qos") == 0) {
		if (n < 3)
			rc = control_fail("missing qos subcommand");
		else if (strcmp(args[2], "set-dpi") == 0)
			rc = cmd_qos_set_dpi(n, args);
		else if (strcmp(args[2], "del-dpi") == 0)
			rc = cmd_qos_del_dpi(n, args);
		else if (strcmp(args[2], "set-wrr") == 0)
			rc = cmd_qos_set_wrr(n, args);
		else if (strcmp(args[2], "set-shaper") == 0)
			rc = cmd_qos_set_shaper(n, args);
		else
			rc = control_fail("unknown qos subcommand %s", args[2]);
	} else if (strcmp(args[1], "help") == 0) {
		usage(stdout);
		rc = 0;
	} else {
		rc = control_fail("unknown command %s; use --help", args[1]);
	}
	free(args);
	return rc;
}
