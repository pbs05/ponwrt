/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Clean-room Generic Netlink ABI shared by the Airoha kernel drivers,
 * airoha-omcid, airoha-oamd, airoha-soc-ctl, and the LuCI rpcd backend.
 *
 * All integer attributes are native-endian.  Airoha AN7581/AN7583/AN7552
 * and their Linux hosts are little-endian, and this ABI is explicitly
 * little-endian.  Strings are NUL terminated UTF-8.  Byte arrays carry the
 * raw hardware representation.
 */
#ifndef AIROHA_NETLINK_UAPI_H
#define AIROHA_NETLINK_UAPI_H

#include <stdint.h>

#define AIROHA_NL_VERSION                   1U
#define AIROHA_NL_XPON_FAMILY               "airoha_xpon"
#define AIROHA_NL_QOS_FAMILY                "airoha_qos"
#define AIROHA_NL_NPU_FAMILY                "airoha_npu"
#define AIROHA_NL_SOC_FAMILY                "airoha_soc"
#define AIROHA_NL_EVENTS_GROUP              "events"

#define AIROHA_NL_MAX_LOID_LEN              64U
#define AIROHA_NL_MAX_PASSWORD_LEN          64U
#define AIROHA_NL_MAX_VENDOR_LEN            64U
#define AIROHA_NL_MAX_APP_NAME_LEN          32U
#define AIROHA_NL_MAX_NETDEV_LEN            16U
#define AIROHA_NL_SERIAL_NUMBER_LEN         8U
#define AIROHA_NL_PLOAM_PASSWORD_LEN        10U
#define AIROHA_NL_REG_ID_LEN                36U
#define AIROHA_NL_MAC_LEN                   6U
#define AIROHA_NL_TCAM_WORDS                9U
#define AIROHA_NL_ACTION_WORDS              6U
#define AIROHA_NL_IFC_SLOTS                 64U
#define AIROHA_NL_TCAM_SPARE_SLOTS          56U
#define AIROHA_NL_UDF_COUNT                 16U
#define AIROHA_NL_QDMA_CHANNELS             32U
#define AIROHA_NL_QDMA_QUEUES_PER_CHANNEL   8U
#define AIROHA_NL_NPU_HARTS                 8U

/* -------------------------------------------------------------------------
 * Common attributes (reserved for family-agnostic envelopes).
 *
 * ABI v1 rule: each family's numeric values start at 1, so the common
 * attributes overlap every family-specific enum. Do NOT mix common
 * attributes and family-specific attributes at the same top level in one
 * message. The version is the compile-time AIROHA_NL_VERSION, and errors
 * use the normal NLMSG_ERROR errno plus optional extack text.
 * ------------------------------------------------------------------------- */
enum airoha_nl_common_attr {
	AIROHA_NL_A_UNSPEC = 0,
	AIROHA_NL_A_VERSION,
	AIROHA_NL_A_ERROR_CODE,
	AIROHA_NL_A_ERROR_TEXT,
	__AIROHA_NL_A_COMMON_MAX,
};
#define AIROHA_NL_A_COMMON_MAX (__AIROHA_NL_A_COMMON_MAX - 1)

/* -------------------------------------------------------------------------
 * xPON control family ("airoha_xpon")
 * ------------------------------------------------------------------------- */
enum airoha_xpon_cmd {
	AIROHA_XPON_CMD_UNSPEC = 0,
	AIROHA_XPON_CMD_GET_STATE = 1,
	AIROHA_XPON_CMD_SET_MODE = 2,
	AIROHA_XPON_CMD_SET_AUTH = 3,
	AIROHA_XPON_CMD_GET_AUTH = 4,
	AIROHA_XPON_CMD_GET_TCONTS = 5,
	AIROHA_XPON_CMD_GET_STATS = 6,
	AIROHA_XPON_CMD_SET_TX_DISABLE = 7,
	AIROHA_XPON_CMD_GET_BOSA = 8,
	AIROHA_XPON_CMD_PLOAM_KEY_ROTATE = 9,
	AIROHA_XPON_CMD_EVENT = 10,
	AIROHA_XPON_CMD_SET_TCONT = 11,
	AIROHA_XPON_CMD_SET_OMCI_GEM = 12,
	__AIROHA_XPON_CMD_MAX,
};

enum airoha_xpon_attr {
	AIROHA_XPON_A_UNSPEC = 0,
	AIROHA_XPON_A_MODE,          /* u32 enum airoha_pon_mode */
	AIROHA_XPON_A_LINE_STATE,    /* u32: 0 down, 1 registering, 2 O5/online */
	AIROHA_XPON_A_PLOAM_STATE,   /* u32 */
	AIROHA_XPON_A_NETDEV,        /* string */
	AIROHA_XPON_A_LOID,          /* string */
	AIROHA_XPON_A_PASSWORD,      /* string */
	AIROHA_XPON_A_SERIAL_NUMBER, /* 8 bytes */
	AIROHA_XPON_A_REG_ID,        /* u32 */
	AIROHA_XPON_A_VENDOR,        /* string */
	AIROHA_XPON_A_AUTH_VALID,    /* u8 */
	AIROHA_XPON_A_TCONT,         /* u32 */
	AIROHA_XPON_A_GEM_OR_LLID,   /* u32 */
	AIROHA_XPON_A_OUTER_VID,     /* u32 */
	AIROHA_XPON_A_TCONT_VALID,   /* u8 */
	AIROHA_XPON_A_TX_PACKETS,    /* u64 */
	AIROHA_XPON_A_TX_BYTES,      /* u64 */
	AIROHA_XPON_A_RX_PACKETS,    /* u64 */
	AIROHA_XPON_A_RX_BYTES,      /* u64 */
	AIROHA_XPON_A_RX_POWER_UW,   /* u32 */
	AIROHA_XPON_A_TX_POWER_UW,   /* u32 */
	AIROHA_XPON_A_VOLTAGE_MV,    /* u32 */
	AIROHA_XPON_A_TEMPERATURE_MC,/* s32 millidegree C */
	AIROHA_XPON_A_BIAS_UA,       /* u32 */
	AIROHA_XPON_A_TX_DISABLE,    /* u8 */
	AIROHA_XPON_A_BOSA_VENDOR,   /* string */
	AIROHA_XPON_A_KEY_SLOT,      /* u32 */
	AIROHA_XPON_A_EVENT,         /* u32 */
	AIROHA_XPON_A_ALLOC_ID,      /* u32 */
	AIROHA_XPON_A_OMCI_GEM,      /* u32 */
	AIROHA_XPON_A_SUPPORTED_MODES, /* u32 bitmask indexed by enum airoha_pon_mode */
	AIROHA_XPON_A_PLOAM_PASSWORD,  /* binary 0..10 bytes (G.984.3 PLOAM password) */
	AIROHA_XPON_A_REG_ID_BYTES,    /* binary 0..36 bytes (G.987.3/G.9807.1 Registration-ID) */
	AIROHA_XPON_A_ONU_MAC,         /* binary 6 bytes (runtime pon0 ONU MAC; all-zeros restores factory) */
	AIROHA_XPON_A_FACTORY_MAC,     /* binary 6 bytes (read-only factory pon0 MAC captured at probe) */
	AIROHA_XPON_A_ONU_MAC_OVERRIDE,/* u8: 1 if runtime ONU MAC override is active */
	AIROHA_XPON_A_RX_POWER_01UW,   /* u32: 0.1 uW units (SFF-8472 native) */
	AIROHA_XPON_A_TX_POWER_01UW,   /* u32: 0.1 uW units (SFF-8472 native) */
	__AIROHA_XPON_A_MAX,
};
#define AIROHA_XPON_A_MAX (__AIROHA_XPON_A_MAX - 1)

enum airoha_xpon_event {
	AIROHA_XPON_EVENT_LINE_UP = 1,
	AIROHA_XPON_EVENT_LINE_DOWN = 2,
	AIROHA_XPON_EVENT_TCONT_RETIRED = 3,
	AIROHA_XPON_EVENT_KEY_ROTATED = 4,
	AIROHA_XPON_EVENT_ALLOC_ASSIGNED = 5,
};

/* -------------------------------------------------------------------------
 * QoS / IFC / PPE audit family ("airoha_qos")
 * ------------------------------------------------------------------------- */
enum airoha_qos_cmd {
	AIROHA_QOS_CMD_UNSPEC = 0,
	AIROHA_QOS_CMD_GET_IFC_COUNTERS = 1,
	AIROHA_QOS_CMD_GET_QUEUE_STATS = 2,
	AIROHA_QOS_CMD_ADD_IFC_RULE = 3,
	AIROHA_QOS_CMD_DEL_IFC_RULE = 4,
	AIROHA_QOS_CMD_SET_UDF = 5,
	AIROHA_QOS_CMD_ADD_DPI_RULE = 6,
	AIROHA_QOS_CMD_DEL_DPI_RULE = 7,
	AIROHA_QOS_CMD_GET_DPI_RULES = 8,
	AIROHA_QOS_CMD_SET_WRR = 9,
	AIROHA_QOS_CMD_SET_SHAPER = 10,
	AIROHA_QOS_CMD_GET_PPE_OVERVIEW = 11,
	__AIROHA_QOS_CMD_MAX,
};

enum airoha_qos_attr {
	AIROHA_QOS_A_UNSPEC = 0,
	AIROHA_QOS_A_SLOT,          /* u32 0..63 */
	AIROHA_QOS_A_PRIORITY,      /* u32 */
	AIROHA_QOS_A_TCAM_WORDS,    /* 9 x u32, raw IFC classifier words */
	AIROHA_QOS_A_ACTION_WORDS,  /* 6 x u32, raw IFC action words */
	AIROHA_QOS_A_UDF_INDEX,     /* u32 0..15 */
	AIROHA_QOS_A_UDF_OFFSET,    /* u32 byte offset from frame start */
	AIROHA_QOS_A_UDF_LENGTH,    /* u32 bytes, 1..4 */
	AIROHA_QOS_A_UDF_MASK,      /* u32 */
	AIROHA_QOS_A_APP_NAME,      /* string */
	AIROHA_QOS_A_DSCP,          /* u32 0..63 */
	AIROHA_QOS_A_RATE_KBPS,     /* u32 */
	AIROHA_QOS_A_CHANNEL,       /* u32 0..31 */
	AIROHA_QOS_A_QUEUE,         /* u32 0..7 */
	AIROHA_QOS_A_WEIGHT,        /* u32 */
	AIROHA_QOS_A_SHAPER_BPS,    /* u64 */
	AIROHA_QOS_A_PACKETS,       /* u64 */
	AIROHA_QOS_A_BYTES,         /* u64 */
	AIROHA_QOS_A_HITS,          /* u64 */
	AIROHA_QOS_A_ACTIVE,        /* u8 */
	AIROHA_QOS_A_PPE_ENTRIES,   /* u32 */
	AIROHA_QOS_A_PPE_SRAM,      /* u32 */
	AIROHA_QOS_A_PPE_DRAM,      /* u32 */
	AIROHA_QOS_A_PPE_UNBIND_AGE,/* u32 seconds */
	AIROHA_QOS_A_PPE2_PRESENT,  /* u8 */
	AIROHA_QOS_A_VIP_HITS,      /* u64 */
	AIROHA_QOS_A_VIP_BYTES,     /* u64 */
	__AIROHA_QOS_A_MAX,
};
#define AIROHA_QOS_A_MAX (__AIROHA_QOS_A_MAX - 1)

/* -------------------------------------------------------------------------
 * NPU lifecycle family ("airoha_npu")
 * ------------------------------------------------------------------------- */
enum airoha_npu_cmd {
	AIROHA_NPU_CMD_UNSPEC = 0,
	AIROHA_NPU_CMD_GET_HARTS = 1,
	AIROHA_NPU_CMD_SET_ROLE = 2,
	AIROHA_NPU_CMD_RESET_HART = 3,
	AIROHA_NPU_CMD_SET_POWER = 4,
	AIROHA_NPU_CMD_GET_PLUGINS = 5,
	AIROHA_NPU_CMD_GET_MAILBOX_STATS = 6,
	AIROHA_NPU_CMD_GET_APP_STATS = 7,
	__AIROHA_NPU_CMD_MAX,
};

enum airoha_npu_role {
	AIROHA_NPU_ROLE_OFF = 0,
	AIROHA_NPU_ROLE_SUPERVISOR = 1,
	AIROHA_NPU_ROLE_WFO_RX = 2,
	AIROHA_NPU_ROLE_WFO_TX = 3,
	AIROHA_NPU_ROLE_DBA = 4,
	AIROHA_NPU_ROLE_TUNNEL = 5,       /* Tunnel Encap (VXLAN/SRv6/MAP-T) */
	AIROHA_NPU_ROLE_M2U = 6,
	AIROHA_NPU_ROLE_SQM = 7,          /* SQM Uplink (WAN FQ-CoDel) */
	AIROHA_NPU_ROLE_TR471 = 8,
	AIROHA_NPU_ROLE_DPI = 9,          /* L7 DPI & Audit Stream Aggregator */
	AIROHA_NPU_ROLE_SQM_DL = 10,      /* SQM Downlink (LAN FQ-CoDel) */
	AIROHA_NPU_ROLE_TUNNEL_DECAP = 11,/* Tunnel Decap (VXLAN/SRv6/MAP-T) */
};
#define AIROHA_NPU_ROLE_MAX AIROHA_NPU_ROLE_TUNNEL_DECAP

enum airoha_npu_attr {
	AIROHA_NPU_A_UNSPEC = 0,
	AIROHA_NPU_A_HART,          /* u32 0..7 */
	AIROHA_NPU_A_ROLE,          /* u32 enum airoha_npu_role */
	AIROHA_NPU_A_ONLINE,        /* u8 */
	AIROHA_NPU_A_CLOCK_ON,      /* u8 */
	AIROHA_NPU_A_HEARTBEAT,     /* u32 */
	AIROHA_NPU_A_FAULTS,        /* u32 */
	AIROHA_NPU_A_APP_NAME,      /* string */
	AIROHA_NPU_A_APP_STATE,     /* u32 */
	AIROHA_NPU_A_MAILBOX_TIMEOUTS, /* u64 */
	AIROHA_NPU_A_READY_MAGIC,   /* u32 */
	AIROHA_NPU_A_FIRMWARE_BYTES,/* u32 */
	AIROHA_NPU_A_WIFI_PROFILE,  /* u32: 0 = no Wi-Fi, non-zero = Wi-Fi profile */
	AIROHA_NPU_A_STAT_PROCESSED,/* u64: primary micro-app processed counter */
	AIROHA_NPU_A_STAT_SECONDARY,/* u64: secondary counter (emitted/matches/tconts) */
	AIROHA_NPU_A_STAT_DROPS,    /* u64: drops or errors counter */
	AIROHA_NPU_A_STAT_AUX0,     /* u32: role-specific counter 0 */
	AIROHA_NPU_A_STAT_AUX1,     /* u32: role-specific counter 1 */
	AIROHA_NPU_A_STAT_AUX2,     /* u32: role-specific counter 2 */
	AIROHA_NPU_A_STAT_AUX3,     /* u32: role-specific counter 3 */
	AIROHA_NPU_A_STAT_AUX4,     /* u32: role-specific counter 4 */
	AIROHA_NPU_A_STAT_AUX5,     /* u32: role-specific counter 5 */
	AIROHA_NPU_A_BUSY_PCT_X10,  /* u32: 0..1000 (0.0%..100.0% RV32 mcycle load) */
	__AIROHA_NPU_A_MAX,
};
#define AIROHA_NPU_A_MAX (__AIROHA_NPU_A_MAX - 1)

/* -------------------------------------------------------------------------
 * SoC telemetry family ("airoha_soc")
 * ------------------------------------------------------------------------- */
enum airoha_soc_cmd {
	AIROHA_SOC_CMD_UNSPEC = 0,
	AIROHA_SOC_CMD_GET_CAPS = 1,
	AIROHA_SOC_CMD_GET_FE_STATUS = 2,
	AIROHA_SOC_CMD_GET_PCS = 3,
	AIROHA_SOC_CMD_GET_PPE = 4,
	AIROHA_SOC_CMD_GET_BOSA = 5,
	__AIROHA_SOC_CMD_MAX,
};

enum airoha_soc_attr {
	AIROHA_SOC_A_UNSPEC = 0,
	AIROHA_SOC_A_CHIP_FAMILY,       /* u32 */
	AIROHA_SOC_A_CHIP_REVISION,     /* u32 */
	AIROHA_SOC_A_HART_COUNT,        /* u32 */
	AIROHA_SOC_A_HAS_PPE2,          /* u8 */
	AIROHA_SOC_A_HAS_FTTR_OLT,      /* u8 */
	AIROHA_SOC_A_DRIVER_ABI,        /* u32 */
	AIROHA_SOC_A_TX_DISABLE,        /* u8 */
	AIROHA_SOC_A_TX_POWER_UW,       /* u32 */
	AIROHA_SOC_A_RX_POWER_UW,       /* u32 */
	AIROHA_SOC_A_VOLTAGE_MV,        /* u32 */
	AIROHA_SOC_A_TEMPERATURE_MC,    /* s32 */
	AIROHA_SOC_A_BIAS_UA,           /* u32 */
	AIROHA_SOC_A_BOSA_VENDOR,       /* string */
	AIROHA_SOC_A_P2_IQ_PCNT,        /* u32 */
	AIROHA_SOC_A_TOTAL_IQ_PCNT,     /* u32 */
	AIROHA_SOC_A_GDMA2_RX_OK,       /* u32 */
	AIROHA_SOC_A_GDMA2_RX_DROP,     /* u32 */
	AIROHA_SOC_A_QDMA0_FREE_DSCP,   /* u32 */
	AIROHA_SOC_A_QDMA1_FREE_DSCP,   /* u32 */
	AIROHA_SOC_A_PCS_PORT,          /* u32 */
	AIROHA_SOC_A_PCS_LINK,          /* u8 */
	AIROHA_SOC_A_PCS_SPEED_MBPS,    /* u32 */
	AIROHA_SOC_A_PPE_ENTRIES,       /* u32 */
	AIROHA_SOC_A_PPE2_ENTRIES,      /* u32 */
	AIROHA_SOC_A_PPE_DRAM_ENTRIES,  /* u32 */
	AIROHA_SOC_A_PPE_UNBIND_AGE,    /* u32 */
	AIROHA_SOC_A_RATE_ADAPTATION,   /* u8 */
	AIROHA_SOC_A_GLOBAL_DIGITAL_RESET_COUNT, /* u32 */
	__AIROHA_SOC_A_MAX,
};
#define AIROHA_SOC_A_MAX (__AIROHA_SOC_A_MAX - 1)

/* Event payload sent on the "events" multicast group. */
struct airoha_nl_event {
	uint32_t abi_version;
	uint32_t family; /* enum airoha_nl_event_family */
	uint32_t event;
	uint32_t object;
	uint32_t value;
	uint32_t reserved;
} __attribute__((packed));

enum airoha_nl_event_family {
	AIROHA_NL_EVENT_FAMILY_XPON = 1,
	AIROHA_NL_EVENT_FAMILY_QOS = 2,
	AIROHA_NL_EVENT_FAMILY_NPU = 3,
	AIROHA_NL_EVENT_FAMILY_SOC = 4,
};

/* IFC slot allocation policy enforced by kmod-airoha-ifc-qos:
 * slots 0..7 are the non-removable control-plane VIP cage, slots 8..63 are
 * available to the QoS API.  These constants are part of the ABI, not policy.
 */
#define AIROHA_NL_IFC_VIP_SLOTS             8U
#define AIROHA_NL_IFC_FIRST_USER_SLOT       8U

_Static_assert(sizeof(struct airoha_nl_event) == 24, "netlink event ABI is 24 bytes");
_Static_assert(AIROHA_NL_TCAM_WORDS * 4U == 36U, "IFC TCAM rule is 36 bytes");
_Static_assert(AIROHA_NL_ACTION_WORDS * 4U == 24U, "IFC action is 24 bytes");
_Static_assert(AIROHA_NL_IFC_SLOTS == AIROHA_NL_IFC_VIP_SLOTS + AIROHA_NL_TCAM_SPARE_SLOTS,
	       "64 IFC slots = 8 VIP + 56 user slots");
_Static_assert(AIROHA_NL_QDMA_CHANNELS * AIROHA_NL_QDMA_QUEUES_PER_CHANNEL == 256U,
	       "QDMA 32 channels x 8 queues");
_Static_assert(AIROHA_NL_PLOAM_PASSWORD_LEN == 10U, "G.984.3 PLOAM password is 10 bytes");
_Static_assert(AIROHA_NL_REG_ID_LEN == 36U, "G.987.3/G.9807.1 Registration-ID is 36 bytes");
_Static_assert(AIROHA_NL_MAC_LEN == 6U, "Ethernet MAC address is 6 bytes");

#endif /* AIROHA_NETLINK_UAPI_H */