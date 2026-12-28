/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * Clean-room Non-Coherent DMA Mailbox ABI between ARMv8 Linux Host and
 * 6/8-Hart RISC-V 32-bit OpenNPU Microkernel.
 */
#ifndef AIROHA_NPU_MBOX_H
#define AIROHA_NPU_MBOX_H

#include <stdint.h>

#define AIROHA_NPU_MAX_HARTS            8U
#define AIROHA_NPU_MAX_FUNCS            10U
#define AIROHA_NPU_MBOX2HOST_IDX        8U
#define AIROHA_NPU_MBOX_SLOT_ALIGN      256U /* Mandatory cache-line safe alignment */
#define AIROHA_NPU_READY_MAGIC          0x4F4E5055U /* "ONPU" in CR_NPU_MIB13 */

/* Offsets from AIROHA_NPU_CLUSTER_BASE (0x1ec06000 on NPUv2) */
#define AIROHA_NPU_BOOT_TRIGGER_REG     0x000U /* Bit 0: Cold boot Hart0; Bit 1: Reboot masked harts */
#define AIROHA_NPU_BOOT_CONFIG_REG      0x004U /* Bits[7:0]: Enable mask; Bits[15:8]: Reboot mask */
#define AIROHA_NPU_BOOT_BASE_REG(h)     (0x020U + ((uint32_t)(h) << 2))

/* Offsets from AIROHA_NPU_MBOX_BASE (0x1ec0c000) */
#define AIROHA_NPU_MBOX_INTR_STS        0x000U /* Bits[7:0]: Host->Hart0..7; Bit 8: NPU->Host */
#define AIROHA_NPU_MBOX_INT_MASK0       0x004U
#define AIROHA_NPU_MBOX_INT_MASK8       0x024U
#define AIROHA_NPU_MBQ_CTRL0(q)         (0x030U + ((uint32_t)(q) << 4)) /* PhysAddr (q=0..7) or CoreID (q=8) */
#define AIROHA_NPU_MBQ_CTRL1(q)         (0x034U + ((uint32_t)(q) << 4)) /* Byte Length */
#define AIROHA_NPU_MBQ_CTRL2(q)         (0x038U + ((uint32_t)(q) << 4)) /* Kick Sequence (+1 triggers IRQ) */
#define AIROHA_NPU_MBQ_CTRL3(q)         (0x03cU + ((uint32_t)(q) << 4)) /* union airoha_npu_mbox_arg */
#define AIROHA_NPU_MIB_REG(n)           (0x140U + ((uint32_t)(n) << 2)) /* n = 0..31 */

/* Dedicated MIB Register Contracts */
#define AIROHA_NPU_MIB_WDOG_STATUS      8U
#define AIROHA_NPU_MIB_READY_MAGIC      13U
#define AIROHA_NPU_MIB_HUNG_CORE_MASK   19U
#define AIROHA_NPU_MIB_UART_MUTE        21U /* Non-zero mutes RV32 direct UART0 prints */

enum airoha_npu_func_id {
    AIROHA_MFUNC_WIFI   = 0, /* Eagle/Kite WED & RRO offload */
    AIROHA_MFUNC_TUNNEL = 1, /* VXLAN / SRv6 / MAP-T via PSE Port 6 */
    AIROHA_MFUNC_NOTIFY = 2, /* System & Hart lifecycle control */
    AIROHA_MFUNC_DBA    = 3, /* xPON T-CONT DBA queue monitor */
    AIROHA_MFUNC_TR471  = 4, /* Wire-speed UDP TR-471 speedtest */
    AIROHA_MFUNC_M2U    = 5, /* Clean-room 0-CPU IPTV Multicast-to-Unicast */
    AIROHA_MFUNC_SQM    = 6, /* Clean-room RV32 FQ-CoDel shaper (UL/DL) */
    AIROHA_MFUNC_DPI    = 7, /* Clean-room RV32 L7 DPI & Audit Aggregator */
    AIROHA_MFUNC_SCHED  = 8, /* Cooperative multi-role scheduler & work pool */
    AIROHA_MFUNC_TCN    = 9, /* Pure-integer Q16/Q15 1D-TCN inference & SGD */
};

/* -------------------------------------------------------------------------
 * Shared Micro-App Mailbox Opcodes & Payloads (must fit within 240B slot)
 * ------------------------------------------------------------------------- */

/* AIROHA_MFUNC_SQM opcodes (independent per-hart UL / DL instances) */
#define AIROHA_NPU_SQM_CMD_GET_STATS      0U
#define AIROHA_NPU_SQM_CMD_RESET_STATS    1U
#define AIROHA_NPU_SQM_CMD_SET_CONFIG     2U
#define AIROHA_NPU_SQM_CMD_ENQUEUE_PROBE  3U
#define AIROHA_NPU_SQM_CMD_SET_L4S        4U
#define AIROHA_NPU_SQM_CMD_GET_L4S_STATS  5U

struct airoha_npu_l4s_cfg {
    uint32_t enabled;        /* 1 = enable RFC 9332 DualPI2 L4S ECN marking */
    uint32_t target_us;      /* Queue delay target in us (default 15000) */
    uint32_t tupdate_us;     /* PI update interval in us (default 16000) */
    uint32_t alpha_q16;      /* Proportional gain in Q16.16 (default 0.16*65536) */
    uint32_t beta_q16;       /* Integral gain in Q16.16 (default 3.2*65536) */
    uint32_t k_factor;       /* L4S coupling factor k (default 2) */
    uint32_t qdepth_scale_us;/* QDMA descriptor depth -> us conversion factor */
    uint32_t reserved;
};

struct airoha_npu_l4s_stats {
    uint32_t l4s_pkts;       /* ECT(1) / CE packets evaluated */
    uint32_t l4s_ce_marked;  /* Packets marked CE via DualPI2 + Bridge inline patch */
    uint32_t classic_pkts;   /* Classic ECT(0) / Not-ECT packets evaluated */
    uint32_t classic_marked; /* Classic ECN-marked or dropped packets */
    uint32_t last_qdepth;    /* Last sampled hardware QDMA queue depth */
    uint32_t last_qdelay_us; /* Estimated queuing delay (us) */
    uint32_t prob_q16;       /* Current base drop/mark probability (0..65536) */
    uint32_t bridge_patches; /* Inline 16-bit header patches submitted to Bridge */
};

/* AIROHA_MFUNC_TR471 opcodes (10G wire-speed BBF TR-471 UDP speedtest) */
#define AIROHA_NPU_TR471_CMD_START        0U
#define AIROHA_NPU_TR471_CMD_STOP         1U
#define AIROHA_NPU_TR471_CMD_GET_STATS    2U
#define AIROHA_NPU_TR471_CMD_RX_SAMPLE    3U

struct airoha_npu_tr471_cfg {
    uint32_t rate_mbps;      /* Target rate 1..10000 Mbps */
    uint32_t payload_bytes;  /* UDP payload size 64..1472 */
    uint32_t duration_ms;    /* Test duration ms (0 = continuous) */
    uint32_t dst_ip;         /* Network byte order IPv4 */
    uint32_t src_ip;
    uint16_t dst_port;
    uint16_t src_port;
    uint8_t  dst_fport;      /* PSE target port (GDMA1/2/3/4) */
    uint8_t  bridge_ch;      /* NPU Bridge egress channel (0..7) */
    uint8_t  dscp;
    uint8_t  flags;          /* bit0=tx_gen, bit1=rx_check */
};

struct airoha_npu_tr471_stats {
    uint64_t tx_pkts;
    uint64_t tx_bytes;
    uint64_t rx_pkts;
    uint64_t rx_bytes;
    uint32_t rx_lost;
    uint32_t rx_ooo;
    uint32_t owdv_min_us;
    uint32_t owdv_max_us;
    uint32_t owdv_avg_us;
    uint32_t achieved_mbps;
    uint32_t active;
    uint32_t hart_id;
};

struct airoha_npu_sqm_probe_req {
    uint32_t proto;
    uint8_t  src_ip[4];
    uint8_t  dst_ip[4];
    uint16_t sport;
    uint16_t dport;
    uint16_t pkt_len;
    uint8_t  qid;
    uint8_t  count;          /* 1..16 synthetic frames to enqueue+drain */
};

struct airoha_npu_sqm_stats {
    uint32_t enqueued;
    uint32_t dequeued;
    uint32_t emitted;
    uint32_t drop_limit;
    uint32_t drop_flowlim;
    uint32_t drop_aqm;
    uint32_t drop_cookie;
    uint32_t drop_ring;
    uint32_t queue_len;
    uint32_t total_drops;
    uint32_t aqm_drops;
    uint32_t queue_cap;
    uint32_t flow_queues;
    uint32_t disabled_pass;
    uint32_t direction;      /* 0 = Uplink (WAN), 1 = Downlink (LAN) */
    uint32_t hart_id;
};

/* AIROHA_MFUNC_TUNNEL opcodes (independent per-hart Encap / Decap instances) */
#define AIROHA_NPU_TUN_CMD_SET_VXLAN      0U
#define AIROHA_NPU_TUN_CMD_SET_SRV6       1U
#define AIROHA_NPU_TUN_CMD_SET_MAPT       2U
#define AIROHA_NPU_TUN_CMD_SET_MTU        3U
#define AIROHA_NPU_TUN_CMD_GET_STATS      4U
#define AIROHA_NPU_TUN_CMD_SELF_TEST      5U

struct airoha_npu_tunnel_stats {
    uint32_t encap_ok;
    uint32_t decap_ok;
    uint32_t mtu_errors;
    uint32_t fmt_errors;
    uint32_t room_errors;
    uint32_t direction;      /* 0 = Encap, 1 = Decap */
    uint32_t hart_id;
    uint32_t reserved;
};

/* AIROHA_MFUNC_DPI opcodes (RV32 L7 DPI & Audit Stream Aggregator) */
#define AIROHA_NPU_DPI_CMD_GET_STATS      0U
#define AIROHA_NPU_DPI_CMD_RESET_STATS    1U
#define AIROHA_NPU_DPI_CMD_CLEAR_RULES    2U
#define AIROHA_NPU_DPI_CMD_ADD_RULE       3U
#define AIROHA_NPU_DPI_CMD_CLASSIFY_PKT   4U
#define AIROHA_NPU_DPI_CMD_AUDIT_INGEST   5U
#define AIROHA_NPU_DPI_CMD_AUDIT_DRAIN    6U

#define AIROHA_NPU_DPI_MAX_RULES          64U
#define AIROHA_NPU_DPI_MAX_BUCKETS        64U
#define AIROHA_NPU_DPI_RULE_LEN           48U
#define AIROHA_NPU_DPI_HOST_LEN           64U
#define AIROHA_NPU_DPI_PKT_SAMPLE_MAX     192U
#define AIROHA_NPU_DPI_AUDIT_BATCH_MAX    8U
#define AIROHA_NPU_DPI_AUDIT_DRAIN_MAX    6U

enum airoha_npu_dpi_l7_proto {
    AIROHA_NPU_DPI_L7_UNKNOWN   = 0,
    AIROHA_NPU_DPI_L7_TLS_SNI   = 1,
    AIROHA_NPU_DPI_L7_HTTP_HOST = 2,
    AIROHA_NPU_DPI_L7_BT_PEER   = 3,
    AIROHA_NPU_DPI_L7_BT_DHT    = 4,
    AIROHA_NPU_DPI_L7_BT_UTP    = 5,
    AIROHA_NPU_DPI_L7_STUN      = 6,
};

#define AIROHA_NPU_DPI_PKT_F_AUDIT        (1U << 0) /* Also fold hit into audit bucket */
#define AIROHA_NPU_DPI_RULE_F_EXACT       (1U << 0) /* Exact host match (else suffix) */
#define AIROHA_NPU_DPI_RULE_F_BT          (1U << 1) /* Tag match as P2P/BT */

struct airoha_npu_dpi_rule_req {
    uint8_t  grp_id;
    uint8_t  cos;
    uint8_t  flags;
    uint8_t  pattern_len;
    char     pattern[AIROHA_NPU_DPI_RULE_LEN];
};

struct airoha_npu_dpi_pkt_req {
    uint8_t  ip_proto;       /* 6 = TCP, 17 = UDP */
    uint8_t  flags;          /* AIROHA_NPU_DPI_PKT_F_* */
    uint16_t sport;          /* host byte order */
    uint16_t dport;          /* host byte order */
    uint16_t payload_len;    /* <= AIROHA_NPU_DPI_PKT_SAMPLE_MAX */
    uint8_t  src_mac[6];
    uint16_t pkt_bytes;      /* original full packet size for audit accounting */
    uint8_t  payload[AIROHA_NPU_DPI_PKT_SAMPLE_MAX];
};

struct airoha_npu_dpi_pkt_rsp {
    uint8_t  matched;        /* 1 if rule or P2P/STUN matched */
    uint8_t  l7_proto;       /* enum airoha_npu_dpi_l7_proto */
    uint8_t  grp_id;
    uint8_t  cos;
    uint8_t  flags;          /* bit0=bt_p2p, bit1=rule_hit, bit2=host_extracted */
    uint8_t  host_len;
    uint16_t reserved;
    char     host[AIROHA_NPU_DPI_HOST_LEN];
};

struct airoha_npu_dpi_audit_event {
    uint8_t  mac[6];
    uint8_t  grp_id;
    uint8_t  l7_proto;
    uint32_t rx_bytes;
    uint32_t tx_bytes;
    uint32_t hits;
    uint32_t ts_sec;
};

struct airoha_npu_dpi_audit_batch {
    uint32_t count;          /* 1..AIROHA_NPU_DPI_AUDIT_BATCH_MAX */
    uint32_t reserved;
    struct airoha_npu_dpi_audit_event events[AIROHA_NPU_DPI_AUDIT_BATCH_MAX];
};

struct airoha_npu_dpi_audit_bucket {
    uint8_t  mac[6];
    uint8_t  grp_id;
    uint8_t  l7_proto;
    uint32_t hits;
    uint32_t last_ts;
    uint64_t rx_bytes;
    uint64_t tx_bytes;
};

struct airoha_npu_dpi_audit_drain_rsp {
    uint32_t total_active;
    uint32_t returned;
    uint32_t next_idx;
    uint32_t reserved;
    struct airoha_npu_dpi_audit_bucket buckets[AIROHA_NPU_DPI_AUDIT_DRAIN_MAX];
};

struct airoha_npu_dpi_stats {
    uint32_t pkts_classified;
    uint32_t tls_sni_hits;
    uint32_t http_host_hits;
    uint32_t p2p_bt_hits;
    uint32_t stun_hits;
    uint32_t rule_matches;
    uint32_t active_rules;
    uint32_t max_rules;
    uint32_t audit_events_in;
    uint32_t audit_batches_in;
    uint32_t audit_buckets_active;
    uint32_t audit_bucket_evictions;
    uint32_t audit_drains;
    uint32_t parse_errors;
    uint32_t hart_id;
    uint32_t reserved;
};

/* AIROHA_MFUNC_SCHED opcodes (Cooperative Multi-Role Scheduler & Work Pool) */
#define AIROHA_NPU_SCHED_CMD_GET_STATS      0U
#define AIROHA_NPU_SCHED_CMD_SET_CONFIG     1U
#define AIROHA_NPU_SCHED_CMD_SET_ROLE_MASK  2U
#define AIROHA_NPU_SCHED_CMD_RESET_STATS    3U
#define AIROHA_NPU_SCHED_CMD_PING_JOB       4U

#define AIROHA_NPU_SCHED_MODE_PINNED        0U
#define AIROHA_NPU_SCHED_MODE_AUTO          1U
#define AIROHA_NPU_SCHED_PRIO_RT            0U
#define AIROHA_NPU_SCHED_PRIO_BG            1U

struct airoha_npu_sched_cfg {
    uint32_t mode;               /* 0=pinned (Hart 0), 1=auto least-loaded pool */
    uint32_t worker_mask;        /* bitmask of harts eligible for pooled work */
    uint32_t bg_budget_us;       /* per-tick BG time-slice budget in us */
    uint32_t hot_thresh_x10;     /* busy_pct_x10 cutoff to skip busy harts (e.g. 650) */
};

struct airoha_npu_sched_role_mask_req {
    uint32_t hart;               /* target hart 0..7 */
    uint32_t role_mask;          /* bitmask of (1u << enum npu_role_id) */
};

struct airoha_npu_sched_ping_req {
    uint32_t prio;               /* 0=RT, 1=BG */
    uint32_t seq;                /* caller cookie echoed back */
};

struct airoha_npu_sched_ping_rsp {
    uint32_t exec_hart;          /* hart that actually executed the job */
    uint32_t prio;
    uint32_t latency_us;
    uint32_t seq;
};

struct airoha_npu_sched_stats {
    uint32_t mode;
    uint32_t worker_mask;
    uint32_t active_workers;     /* bitmask of online worker harts */
    uint32_t bg_budget_us;
    uint32_t hot_thresh_x10;
    uint32_t jobs_enqueued;
    uint32_t jobs_completed;
    uint32_t jobs_stolen;        /* jobs offloaded/migrated to idle worker harts */
    uint32_t rt_jobs;
    uint32_t bg_slices;
    uint32_t bg_pending;
    uint32_t last_worker_hart;
    uint32_t role_mask[AIROHA_NPU_MAX_HARTS];
    uint32_t hart_jobs[AIROHA_NPU_MAX_HARTS];
    uint32_t hart_bg_slices[AIROHA_NPU_MAX_HARTS];
    uint32_t busy_pct_x10[AIROHA_NPU_MAX_HARTS];
};

/* AIROHA_MFUNC_TCN opcodes (Pure-Integer Q16/Q15 1D-TCN Inference & Online SGD) */
#define AIROHA_NPU_TCN_CMD_GET_STATS        0U
#define AIROHA_NPU_TCN_CMD_INFER            1U
#define AIROHA_NPU_TCN_CMD_RESET            2U
#define AIROHA_NPU_TCN_CMD_SELFTEST         3U

#define AIROHA_NPU_TCN_SEQ_LEN              16U
#define AIROHA_NPU_TCN_IN_CH                5U
#define AIROHA_NPU_TCN_F_HAS_LABEL          (1U << 0)
#define AIROHA_NPU_TCN_F_DO_TRAIN           (1U << 1)

struct airoha_npu_tcn_infer_req {
    uint16_t wan_idx;
    uint16_t base_weight;
    uint8_t  flags;              /* AIROHA_NPU_TCN_F_* */
    uint8_t  seq_len;            /* 1..16; left-padded with frame 0 if < 16 */
    uint16_t label_risk_q15;     /* 0..32768 */
    uint16_t label_stab_q15;     /* 0..32768 */
    uint16_t reserved;
    uint16_t x_q15[AIROHA_NPU_TCN_SEQ_LEN][AIROHA_NPU_TCN_IN_CH];
};

struct airoha_npu_tcn_infer_rsp {
    uint16_t risk_q15;           /* 0..32768 */
    uint16_t stability_q15;      /* 0..32768 */
    uint32_t factor_q16;         /* 16384..98304 (0.25..1.50) */
    uint16_t eff_weight;         /* 1..100 */
    uint8_t  formula_fallback;
    uint8_t  breaker_tripped;
    uint8_t  exec_hart;
    uint8_t  train_queued;
    uint16_t infer_us;
    uint32_t rolling_mae_q15;    /* 0..32768 */
    uint32_t inferences;
    uint32_t train_steps;
    uint32_t ring_count;
    uint32_t last_train_hart;
};

struct airoha_npu_tcn_stats {
    uint32_t enabled;
    uint32_t param_count;        /* 362 */
    uint32_t inferences;
    uint32_t train_steps;
    uint32_t train_batches;
    uint32_t ring_count;
    uint32_t ring_cap;           /* 512 */
    uint32_t mae_count;
    uint32_t rolling_mae_q15;    /* 0..32768 */
    uint32_t breaker_tripped;
    uint32_t last_exec_hart;
    uint32_t last_train_hart;
    uint32_t last_infer_us;
    uint32_t last_train_slice_us;
    uint32_t pending_train_steps;
    uint32_t active_w_bank;
};

struct airoha_npu_tcn_selftest_rsp {
    uint32_t passed;
    uint32_t idle_risk_q15;
    uint32_t cong_risk_q15;
    uint32_t exec_hart;
    uint32_t train_hart;
    uint32_t infer_us;
    uint32_t train_steps_delta;
    uint32_t reserved;
};

union airoha_npu_mbox_arg {
    struct {
        uint16_t block_mode  : 1;  /* bit 0 */
        uint16_t done_bit    : 1;  /* bit 1 */
        uint16_t ret_status  : 3;  /* bits 4:2 */
        uint16_t static_buff : 1;  /* bit 5 */
        uint16_t reserved    : 5;  /* bits 10:6 */
        uint16_t func_id     : 4;  /* bits 14:11 (silicon & mainline MBOX_MSG_FUNC_ID) */
        uint16_t reserved_hi : 1;  /* bit 15 */
    } bits;
    uint16_t raw;
};

/* 256-Byte Aligned Static Mailbox Slot (Shared via Coherent/Explicitly-Synced DMA) */
struct airoha_npu_mbox_slot {
    uint32_t cmd_opcode;
    uint32_t seq_cookie;
    uint32_t status_code;
    uint32_t payload_bytes;
    uint8_t  payload[240];
} __attribute__((aligned(256)));

_Static_assert(sizeof(union airoha_npu_mbox_arg)               == 2,   "mbox_arg must be 16-bit");
_Static_assert(sizeof(struct airoha_npu_mbox_slot)             == 256, "mbox_slot must be 256B aligned");
_Static_assert(sizeof(struct airoha_npu_sqm_probe_req)         <= 240, "sqm_probe_req fits mailbox");
_Static_assert(sizeof(struct airoha_npu_sqm_stats)             == 64,  "sqm_stats must be 64B");
_Static_assert(sizeof(struct airoha_npu_tunnel_stats)          == 32,  "tunnel_stats must be 32B");
_Static_assert(sizeof(struct airoha_npu_dpi_rule_req)          <= 240, "dpi_rule_req fits mailbox");
_Static_assert(sizeof(struct airoha_npu_dpi_pkt_req)           <= 240, "dpi_pkt_req fits mailbox");
_Static_assert(sizeof(struct airoha_npu_dpi_pkt_rsp)           <= 240, "dpi_pkt_rsp fits mailbox");
_Static_assert(sizeof(struct airoha_npu_l4s_cfg)               <= 240, "l4s_cfg fits mailbox");
_Static_assert(sizeof(struct airoha_npu_l4s_stats)             == 32,  "l4s_stats must be 32B");
_Static_assert(sizeof(struct airoha_npu_tr471_cfg)             <= 240, "tr471_cfg fits mailbox");
_Static_assert(sizeof(struct airoha_npu_tr471_stats)           <= 240, "tr471_stats fits mailbox");
_Static_assert(sizeof(struct airoha_npu_dpi_audit_batch)       <= 240, "dpi_audit_batch fits mailbox");
_Static_assert(sizeof(struct airoha_npu_dpi_audit_drain_rsp)   <= 240, "dpi_audit_drain_rsp fits mailbox");
_Static_assert(sizeof(struct airoha_npu_dpi_stats)             == 64,  "dpi_stats must be 64B");
_Static_assert(sizeof(struct airoha_npu_sched_cfg)             == 16,  "sched_cfg must be 16B");
_Static_assert(sizeof(struct airoha_npu_sched_role_mask_req)   == 8,   "sched_role_mask_req must be 8B");
_Static_assert(sizeof(struct airoha_npu_sched_ping_req)        == 8,   "sched_ping_req must be 8B");
_Static_assert(sizeof(struct airoha_npu_sched_ping_rsp)        == 16,  "sched_ping_rsp must be 16B");
_Static_assert(sizeof(struct airoha_npu_sched_stats)           == 176, "sched_stats must be 176B");
_Static_assert(sizeof(struct airoha_npu_tcn_infer_req)         == 172, "tcn_infer_req must be 172B");
_Static_assert(sizeof(struct airoha_npu_tcn_infer_rsp)         == 36,  "tcn_infer_rsp must be 36B");
_Static_assert(sizeof(struct airoha_npu_tcn_stats)             == 64,  "tcn_stats must be 64B");
_Static_assert(sizeof(struct airoha_npu_tcn_selftest_rsp)      == 32,  "tcn_selftest_rsp must be 32B");

#endif /* AIROHA_NPU_MBOX_H */
