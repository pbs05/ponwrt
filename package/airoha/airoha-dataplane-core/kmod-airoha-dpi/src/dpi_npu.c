// SPDX-License-Identifier: GPL-2.0-only
/*
 * Optional OpenNPU RV32 L7 DPI & Audit Stream Aggregator offload bridge.
 *
 * Resolves airoha_npu_mbox_rpc() and airoha_npu_find_hart_by_role() dynamically
 * via symbol_get()/symbol_put() so airoha_dpi.ko stays decoupled and degrades
 * gracefully when OpenNPU is absent.  All mailbox RPCs execute strictly in
 * process context (delayed_work or proc handlers); Netfilter/softirq callers
 * only enqueue into a spin_lock_irqsave() ring buffer.
 */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/mutex.h>
#include <linux/workqueue.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/ktime.h>
#include <linux/string.h>
#include <linux/jiffies.h>
#include <linux/etherdevice.h>

#include "airoha-dpi.h"
#include "airoha_netlink_uapi.h"
#include "airoha_npu_mbox.h"
#include "airoha_npu_export.h"

#define DPI_NPU_AUDIT_RING_SIZE		64U
#define DPI_NPU_AUDIT_RING_MASK		(DPI_NPU_AUDIT_RING_SIZE - 1U)
#define DPI_NPU_BOOT_SYNC_DELAY_MS	3000U
#define DPI_NPU_RPC_OK			1U

struct dpi_npu_handle {
	int (*find_fn)(u32 role);
	int (*rpc_fn)(unsigned int hart, u8 func_id, u32 opcode,
		      const void *tx_payload, u32 tx_len,
		      void *rx_payload, u32 rx_cap, u32 *rx_len,
		      u32 *ret_status);
	int hart;
};

static DEFINE_MUTEX(dpi_npu_ops_lock);
static DEFINE_SPINLOCK(dpi_npu_ring_lock);

static struct airoha_npu_dpi_audit_event dpi_npu_ring[DPI_NPU_AUDIT_RING_SIZE];
static u32 dpi_npu_head;
static u32 dpi_npu_tail;
static u32 dpi_npu_pending;

static struct delayed_work dpi_npu_audit_work;
static struct delayed_work dpi_npu_sync_work;

static bool npu_offload_enabled = true;
static bool dpi_npu_stopping;

static u64 host_batches_sent;
static u64 host_events_sent;
static u32 host_rules_synced;
static u64 host_rpc_errors;

static int selftest_passed;
static char selftest_detail[160] = "not_run";

static int dpi_npu_acquire(struct dpi_npu_handle *h)
{
	int hart;

	memset(h, 0, sizeof(*h));
	h->hart = -1;

	h->find_fn = symbol_get(airoha_npu_find_hart_by_role);
	if (!h->find_fn)
		return -ENODEV;

	h->rpc_fn = symbol_get(airoha_npu_mbox_rpc);
	if (!h->rpc_fn) {
		symbol_put(airoha_npu_find_hart_by_role);
		h->find_fn = NULL;
		return -ENODEV;
	}

	hart = h->find_fn(AIROHA_NPU_ROLE_DPI);
	if (hart < 0) {
		symbol_put(airoha_npu_mbox_rpc);
		symbol_put(airoha_npu_find_hart_by_role);
		h->rpc_fn = NULL;
		h->find_fn = NULL;
		return -ENODEV;
	}

	h->hart = hart;
	return 0;
}

static void dpi_npu_release(struct dpi_npu_handle *h)
{
	if (h->rpc_fn) {
		symbol_put(airoha_npu_mbox_rpc);
		h->rpc_fn = NULL;
	}
	if (h->find_fn) {
		symbol_put(airoha_npu_find_hart_by_role);
		h->find_fn = NULL;
	}
	h->hart = -1;
}

static int dpi_npu_rpc(const struct dpi_npu_handle *h, u32 opcode,
		       const void *tx, u32 tx_len,
		       void *rx, u32 rx_cap, u32 *rx_len,
		       u32 *ret_status)
{
	u32 st = 0;
	int rc;

	rc = h->rpc_fn((unsigned int)h->hart, AIROHA_MFUNC_DPI, opcode,
		       tx, tx_len, rx, rx_cap, rx_len, &st);
	if (ret_status)
		*ret_status = st;
	return rc;
}

/* Softirq/BH-safe audit producer: never sleeps, never calls symbol_get(). */
void dpi_npu_enqueue_audit(const u8 mac[6], u8 grp_id, u8 l7_proto,
			   u32 rx_bytes, u32 tx_bytes)
{
	struct airoha_npu_dpi_audit_event *ev;
	unsigned long flags;
	u32 pending;

	if (!READ_ONCE(npu_offload_enabled) || READ_ONCE(dpi_npu_stopping))
		return;

	spin_lock_irqsave(&dpi_npu_ring_lock, flags);
	if (dpi_npu_pending >= DPI_NPU_AUDIT_RING_SIZE) {
		dpi_npu_head++;
		dpi_npu_pending--;
	}
	ev = &dpi_npu_ring[dpi_npu_tail & DPI_NPU_AUDIT_RING_MASK];
	if (mac)
		ether_addr_copy(ev->mac, mac);
	else
		memset(ev->mac, 0, sizeof(ev->mac));
	ev->grp_id = grp_id;
	ev->l7_proto = l7_proto;
	ev->rx_bytes = rx_bytes;
	ev->tx_bytes = tx_bytes;
	ev->hits = 1U;
	ev->ts_sec = (u32)ktime_get_real_seconds();
	dpi_npu_tail++;
	dpi_npu_pending++;
	pending = dpi_npu_pending;
	spin_unlock_irqrestore(&dpi_npu_ring_lock, flags);

	if (READ_ONCE(dpi_npu_stopping))
		return;

	if (pending >= 4U)
		mod_delayed_work(system_wq, &dpi_npu_audit_work, 0);
	else
		schedule_delayed_work(&dpi_npu_audit_work, HZ);
}

static u32 dpi_npu_dequeue_batch(struct airoha_npu_dpi_audit_batch *batch)
{
	unsigned long flags;
	u32 n = 0;

	memset(batch, 0, sizeof(*batch));
	spin_lock_irqsave(&dpi_npu_ring_lock, flags);
	while (dpi_npu_pending > 0 && n < AIROHA_NPU_DPI_AUDIT_BATCH_MAX) {
		batch->events[n] = dpi_npu_ring[dpi_npu_head & DPI_NPU_AUDIT_RING_MASK];
		dpi_npu_head++;
		dpi_npu_pending--;
		n++;
	}
	spin_unlock_irqrestore(&dpi_npu_ring_lock, flags);
	batch->count = n;
	return n;
}

static void dpi_npu_audit_work_fn(struct work_struct *work)
{
	struct airoha_npu_dpi_audit_batch batch;
	struct dpi_npu_handle h;
	bool acquired = false;

	if (READ_ONCE(dpi_npu_stopping) || !READ_ONCE(npu_offload_enabled))
		return;

	mutex_lock(&dpi_npu_ops_lock);
	while (!READ_ONCE(dpi_npu_stopping) && READ_ONCE(npu_offload_enabled)) {
		u32 n, st = 0;
		int rc;

		n = dpi_npu_dequeue_batch(&batch);
		if (n == 0)
			break;

		if (!acquired) {
			if (dpi_npu_acquire(&h) < 0)
				break;
			acquired = true;
		}

		rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_AUDIT_INGEST,
				 &batch, sizeof(batch), NULL, 0, NULL, &st);
		if (rc == 0 && st == DPI_NPU_RPC_OK) {
			host_batches_sent++;
			host_events_sent += n;
		} else {
			host_rpc_errors++;
			break;
		}
	}
	if (acquired)
		dpi_npu_release(&h);
	mutex_unlock(&dpi_npu_ops_lock);
}

static u32 dpi_npu_snapshot_rules(struct airoha_npu_dpi_rule_req *out,
				  u32 max_rules)
{
	const struct dpi_ruleset *rs;
	u32 n = 0, pass, i;

	rcu_read_lock();
	rs = rcu_dereference(dpi_active_rs);
	if (rs && rs->doms) {
		/* Prioritize rules carrying an explicit audit group first. */
		for (pass = 0; pass < 2 && n < max_rules; pass++) {
			for (i = 0; i < rs->n_doms && n < max_rules; i++) {
				const struct dpi_dom_rule *d = &rs->doms[i];

				if (pass == 0 && d->audit_grp == 0)
					continue;
				if (pass == 1 && d->audit_grp != 0)
					continue;
				if (d->dom_len == 0 ||
				    d->dom_len >= AIROHA_NPU_DPI_RULE_LEN ||
				    d->domain[0] == '\0')
					continue;

				memset(&out[n], 0, sizeof(out[n]));
				out[n].grp_id = d->audit_grp;
				out[n].cos = (d->cos <= 7U) ? d->cos : 0U;
				out[n].flags = 0U;
				out[n].pattern_len = d->dom_len;
				memcpy(out[n].pattern, d->domain, d->dom_len);
				n++;
			}
		}
	}
	rcu_read_unlock();
	return n;
}

static int dpi_npu_sync_rules_locked(const struct dpi_npu_handle *h,
				     struct airoha_npu_dpi_rule_req *rules,
				     u32 count)
{
	u32 i, synced = 0, st = 0;
	int rc;

	rc = dpi_npu_rpc(h, AIROHA_NPU_DPI_CMD_CLEAR_RULES,
			 NULL, 0, NULL, 0, NULL, &st);
	if (rc != 0 || st != DPI_NPU_RPC_OK) {
		host_rpc_errors++;
		return rc ? rc : -EIO;
	}

	for (i = 0; i < count; i++) {
		st = 0;
		rc = dpi_npu_rpc(h, AIROHA_NPU_DPI_CMD_ADD_RULE,
				 &rules[i], sizeof(rules[i]),
				 NULL, 0, NULL, &st);
		if (rc != 0 || st != DPI_NPU_RPC_OK) {
			host_rpc_errors++;
			WRITE_ONCE(host_rules_synced, synced);
			return rc ? rc : -EIO;
		}
		synced++;
	}

	WRITE_ONCE(host_rules_synced, synced);
	return 0;
}

static int dpi_npu_sync_rules_now(void)
{
	struct airoha_npu_dpi_rule_req *rules;
	struct dpi_npu_handle h;
	u32 count;
	int rc;

	rules = kcalloc(AIROHA_NPU_DPI_MAX_RULES, sizeof(*rules), GFP_KERNEL);
	if (!rules)
		return -ENOMEM;

	count = dpi_npu_snapshot_rules(rules, AIROHA_NPU_DPI_MAX_RULES);

	mutex_lock(&dpi_npu_ops_lock);
	if (READ_ONCE(dpi_npu_stopping)) {
		rc = -ESHUTDOWN;
		goto out_unlock;
	}
	rc = dpi_npu_acquire(&h);
	if (rc < 0)
		goto out_unlock;
	rc = dpi_npu_sync_rules_locked(&h, rules, count);
	dpi_npu_release(&h);
out_unlock:
	mutex_unlock(&dpi_npu_ops_lock);
	kfree(rules);
	return rc;
}

static void dpi_npu_sync_work_fn(struct work_struct *work)
{
	if (READ_ONCE(dpi_npu_stopping) || !READ_ONCE(npu_offload_enabled))
		return;
	(void)dpi_npu_sync_rules_now();
}

void dpi_npu_schedule_rule_sync(void)
{
	if (READ_ONCE(dpi_npu_stopping) || !READ_ONCE(npu_offload_enabled))
		return;
	mod_delayed_work(system_wq, &dpi_npu_sync_work, msecs_to_jiffies(50));
}

static int dpi_npu_run_selftest(void)
{
	static const u8 tls_pkt[] = {
		/* TLS Record Header (5 bytes) */
		0x16, 0x03, 0x01, 0x00, 0x47,
		/* Handshake Header (4 bytes): ClientHello, len=67 */
		0x01, 0x00, 0x00, 0x43,
		/* ClientHello body (67 bytes) */
		0x03, 0x03,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		0x00,
		0x00, 0x02, 0x13, 0x01,
		0x01, 0x00,
		0x00, 0x18,
		/* SNI extension (24 bytes): server_name = www.youtube.com */
		0x00, 0x00, 0x00, 0x14, 0x00, 0x12, 0x00, 0x00, 0x0f,
		'w', 'w', 'w', '.', 'y', 'o', 'u', 't',
		'u', 'b', 'e', '.', 'c', 'o', 'm',
	};
	static const char http_pkt[] =
		"GET / HTTP/1.1\r\nHost: api.github.com:8080\r\n\r\n";
	static const char bt_magic[] = "BitTorrent protocol";
	static const u8 mac1[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x01 };
	static const u8 mac2[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x02 };
	static const u8 mac3[6] = { 0x02, 0xaa, 0xbb, 0xcc, 0xdd, 0x03 };
	struct airoha_npu_dpi_rule_req *saved_rules;
	struct airoha_npu_dpi_rule_req rule;
	struct airoha_npu_dpi_pkt_req *pkt;
	struct airoha_npu_dpi_pkt_rsp rsp;
	struct airoha_npu_dpi_audit_drain_rsp drain;
	struct dpi_npu_handle h;
	u32 saved_cnt, start_idx = 0, rx_len = 0, st = 0;
	bool ok = false;
	int rc;

	saved_rules = kcalloc(AIROHA_NPU_DPI_MAX_RULES, sizeof(*saved_rules),
			      GFP_KERNEL);
	pkt = kzalloc(sizeof(*pkt), GFP_KERNEL);
	if (!saved_rules || !pkt) {
		kfree(saved_rules);
		kfree(pkt);
		return -ENOMEM;
	}

	saved_cnt = dpi_npu_snapshot_rules(saved_rules, AIROHA_NPU_DPI_MAX_RULES);

	mutex_lock(&dpi_npu_ops_lock);
	selftest_passed = 0;

	if (dpi_npu_acquire(&h) < 0) {
		strscpy(selftest_detail, "no_dpi_hart", sizeof(selftest_detail));
		goto out_unlock;
	}

	/* 1. Clear rules and load test rules */
	rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_CLEAR_RULES,
			 NULL, 0, NULL, 0, NULL, &st);
	if (rc != 0 || st != DPI_NPU_RPC_OK) {
		scnprintf(selftest_detail, sizeof(selftest_detail),
			  "clear_rules_failed:rc=%d,st=%u", rc, st);
		host_rpc_errors++;
		goto out_resync;
	}

	memset(&rule, 0, sizeof(rule));
	rule.grp_id = 4;
	rule.cos = 3;
	rule.pattern_len = 11;
	memcpy(rule.pattern, "youtube.com", 11);
	rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_ADD_RULE,
			 &rule, sizeof(rule), NULL, 0, NULL, &st);
	if (rc != 0 || st != DPI_NPU_RPC_OK) {
		scnprintf(selftest_detail, sizeof(selftest_detail),
			  "add_rule1_failed:rc=%d,st=%u", rc, st);
		host_rpc_errors++;
		goto out_resync;
	}

	memset(&rule, 0, sizeof(rule));
	rule.grp_id = 12;
	rule.cos = 5;
	rule.pattern_len = 10;
	memcpy(rule.pattern, "github.com", 10);
	rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_ADD_RULE,
			 &rule, sizeof(rule), NULL, 0, NULL, &st);
	if (rc != 0 || st != DPI_NPU_RPC_OK) {
		scnprintf(selftest_detail, sizeof(selftest_detail),
			  "add_rule2_failed:rc=%d,st=%u", rc, st);
		host_rpc_errors++;
		goto out_resync;
	}

	/* 2. CLASSIFY_PKT #1: TLS 1.2 ClientHello SNI www.youtube.com */
	memset(pkt, 0, sizeof(*pkt));
	memset(&rsp, 0, sizeof(rsp));
	rx_len = 0;
	st = 0;
	pkt->ip_proto = 6;
	pkt->flags = AIROHA_NPU_DPI_PKT_F_AUDIT;
	pkt->sport = 51001;
	pkt->dport = 443;
	pkt->payload_len = sizeof(tls_pkt);
	ether_addr_copy(pkt->src_mac, mac1);
	pkt->pkt_bytes = 256;
	memcpy(pkt->payload, tls_pkt, sizeof(tls_pkt));
	rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_CLASSIFY_PKT,
			 pkt, sizeof(*pkt), &rsp, sizeof(rsp), &rx_len, &st);
	rsp.host[AIROHA_NPU_DPI_HOST_LEN - 1] = '\0';
	if (rc != 0 || st != DPI_NPU_RPC_OK || rx_len < sizeof(rsp) ||
	    rsp.matched != 1 || rsp.l7_proto != AIROHA_NPU_DPI_L7_TLS_SNI ||
	    rsp.grp_id != 4 || strcmp(rsp.host, "www.youtube.com") != 0) {
		scnprintf(selftest_detail, sizeof(selftest_detail),
			  "tls_failed:rc=%d,st=%u,m=%u,l7=%u,g=%u,h=%s",
			  rc, st, rsp.matched, rsp.l7_proto, rsp.grp_id, rsp.host);
		if (rc != 0 || st != DPI_NPU_RPC_OK)
			host_rpc_errors++;
		goto out_resync;
	}

	/* 3. CLASSIFY_PKT #2: HTTP GET Host: api.github.com:8080 */
	memset(pkt, 0, sizeof(*pkt));
	memset(&rsp, 0, sizeof(rsp));
	rx_len = 0;
	st = 0;
	pkt->ip_proto = 6;
	pkt->flags = AIROHA_NPU_DPI_PKT_F_AUDIT;
	pkt->sport = 51002;
	pkt->dport = 80;
	pkt->payload_len = sizeof(http_pkt) - 1;
	ether_addr_copy(pkt->src_mac, mac2);
	pkt->pkt_bytes = 128;
	memcpy(pkt->payload, http_pkt, sizeof(http_pkt) - 1);
	rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_CLASSIFY_PKT,
			 pkt, sizeof(*pkt), &rsp, sizeof(rsp), &rx_len, &st);
	rsp.host[AIROHA_NPU_DPI_HOST_LEN - 1] = '\0';
	if (rc != 0 || st != DPI_NPU_RPC_OK || rx_len < sizeof(rsp) ||
	    rsp.matched != 1 || rsp.l7_proto != AIROHA_NPU_DPI_L7_HTTP_HOST ||
	    rsp.grp_id != 12 || strcmp(rsp.host, "api.github.com") != 0) {
		scnprintf(selftest_detail, sizeof(selftest_detail),
			  "http_failed:rc=%d,st=%u,m=%u,l7=%u,g=%u,h=%s",
			  rc, st, rsp.matched, rsp.l7_proto, rsp.grp_id, rsp.host);
		if (rc != 0 || st != DPI_NPU_RPC_OK)
			host_rpc_errors++;
		goto out_resync;
	}

	/* 4. CLASSIFY_PKT #3: BitTorrent peer handshake */
	memset(pkt, 0, sizeof(*pkt));
	memset(&rsp, 0, sizeof(rsp));
	rx_len = 0;
	st = 0;
	pkt->ip_proto = 6;
	pkt->flags = AIROHA_NPU_DPI_PKT_F_AUDIT;
	pkt->sport = 51003;
	pkt->dport = 6881;
	pkt->payload_len = 1 + 19 + 48;
	ether_addr_copy(pkt->src_mac, mac3);
	pkt->pkt_bytes = 140;
	pkt->payload[0] = 0x13;
	memcpy(&pkt->payload[1], bt_magic, 19);
	rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_CLASSIFY_PKT,
			 pkt, sizeof(*pkt), &rsp, sizeof(rsp), &rx_len, &st);
	if (rc != 0 || st != DPI_NPU_RPC_OK || rx_len < sizeof(rsp) ||
	    rsp.matched != 1 || rsp.l7_proto != AIROHA_NPU_DPI_L7_BT_PEER) {
		scnprintf(selftest_detail, sizeof(selftest_detail),
			  "bt_failed:rc=%d,st=%u,m=%u,l7=%u",
			  rc, st, rsp.matched, rsp.l7_proto);
		if (rc != 0 || st != DPI_NPU_RPC_OK)
			host_rpc_errors++;
		goto out_resync;
	}

	/* 5. AUDIT_DRAIN(0): assert total_active >= 3 */
	memset(&drain, 0, sizeof(drain));
	rx_len = 0;
	st = 0;
	rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_AUDIT_DRAIN,
			 &start_idx, sizeof(start_idx),
			 &drain, sizeof(drain), &rx_len, &st);
	if (rc != 0 || st != DPI_NPU_RPC_OK ||
	    rx_len < offsetof(struct airoha_npu_dpi_audit_drain_rsp, buckets) ||
	    drain.total_active < 3U) {
		scnprintf(selftest_detail, sizeof(selftest_detail),
			  "drain_failed:rc=%d,st=%u,active=%u",
			  rc, st, drain.total_active);
		if (rc != 0 || st != DPI_NPU_RPC_OK)
			host_rpc_errors++;
		goto out_resync;
	}

	ok = true;
out_resync:
	/* 6. Always restore current host ruleset so production rules persist. */
	if (dpi_npu_sync_rules_locked(&h, saved_rules, saved_cnt) != 0 && ok) {
		strscpy(selftest_detail, "resync_failed", sizeof(selftest_detail));
		ok = false;
	}
	if (ok) {
		selftest_passed = 1;
		strscpy(selftest_detail, "ok", sizeof(selftest_detail));
	}
	dpi_npu_release(&h);
out_unlock:
	mutex_unlock(&dpi_npu_ops_lock);
	kfree(pkt);
	kfree(saved_rules);
	return 0;
}

int dpi_npu_offload_show(struct seq_file *m, void *v)
{
	struct airoha_npu_dpi_stats st;
	struct airoha_npu_dpi_audit_drain_rsp drain;
	struct dpi_npu_handle h;
	u64 batches, events, errors;
	u32 rules_synced, returned = 0, i;
	int hart = -1, passed;
	bool present = false;
	char detail[sizeof(selftest_detail)];

	memset(&st, 0, sizeof(st));
	memset(&drain, 0, sizeof(drain));

	mutex_lock(&dpi_npu_ops_lock);
	if (dpi_npu_acquire(&h) == 0) {
		u32 rx_len = 0, rpc_st = 0, start_idx = 0;
		int rc;

		present = true;
		hart = h.hart;
		rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_GET_STATS,
				 NULL, 0, &st, sizeof(st), &rx_len, &rpc_st);
		if (rc != 0 || rpc_st != DPI_NPU_RPC_OK || rx_len < sizeof(st))
			memset(&st, 0, sizeof(st));

		rx_len = 0;
		rpc_st = 0;
		rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_AUDIT_DRAIN,
				 &start_idx, sizeof(start_idx),
				 &drain, sizeof(drain), &rx_len, &rpc_st);
		if (rc == 0 && rpc_st == DPI_NPU_RPC_OK &&
		    rx_len >= offsetof(struct airoha_npu_dpi_audit_drain_rsp, buckets)) {
			returned = min_t(u32, drain.returned,
					 AIROHA_NPU_DPI_AUDIT_DRAIN_MAX);
		}
		dpi_npu_release(&h);
	}
	batches = host_batches_sent;
	events = host_events_sent;
	rules_synced = READ_ONCE(host_rules_synced);
	errors = host_rpc_errors;
	passed = selftest_passed;
	strscpy(detail, selftest_detail, sizeof(detail));
	mutex_unlock(&dpi_npu_ops_lock);

	seq_printf(m, "enabled=%u\n", READ_ONCE(npu_offload_enabled) ? 1U : 0U);
	seq_printf(m, "npu_present=%u\n", present ? 1U : 0U);
	seq_printf(m, "dpi_hart=%d\n", hart);
	seq_printf(m, "selftest_passed=%d\n", passed);
	seq_printf(m, "selftest_detail=%s\n", detail);
	seq_printf(m, "host_batches_sent=%llu\n", batches);
	seq_printf(m, "host_events_sent=%llu\n", events);
	seq_printf(m, "host_rules_synced=%u\n", rules_synced);
	seq_printf(m, "host_rpc_errors=%llu\n", errors);
	seq_printf(m, "rv32_pkts_classified=%u\n", st.pkts_classified);
	seq_printf(m, "rv32_tls_sni_hits=%u\n", st.tls_sni_hits);
	seq_printf(m, "rv32_http_host_hits=%u\n", st.http_host_hits);
	seq_printf(m, "rv32_p2p_bt_hits=%u\n", st.p2p_bt_hits);
	seq_printf(m, "rv32_stun_hits=%u\n", st.stun_hits);
	seq_printf(m, "rv32_rule_matches=%u\n", st.rule_matches);
	seq_printf(m, "rv32_active_rules=%u\n", st.active_rules);
	seq_printf(m, "rv32_audit_events_in=%u\n", st.audit_events_in);
	seq_printf(m, "rv32_audit_batches_in=%u\n", st.audit_batches_in);
	seq_printf(m, "rv32_audit_buckets_active=%u\n", st.audit_buckets_active);
	seq_printf(m, "rv32_audit_evictions=%u\n", st.audit_bucket_evictions);
	seq_printf(m, "rv32_parse_errors=%u\n", st.parse_errors);
	seq_puts(m, "# buckets\n");
	for (i = 0; i < returned; i++) {
		const struct airoha_npu_dpi_audit_bucket *b = &drain.buckets[i];

		seq_printf(m, "%pM %u %u %u %llu %llu %u\n",
			   b->mac, b->grp_id, b->l7_proto, b->hits,
			   (unsigned long long)b->rx_bytes,
			   (unsigned long long)b->tx_bytes, b->last_ts);
	}
	return 0;
}

static int dpi_npu_reset_stats(void)
{
	struct dpi_npu_handle h;
	int rc = 0;

	mutex_lock(&dpi_npu_ops_lock);
	if (dpi_npu_acquire(&h) == 0) {
		u32 st = 0;

		rc = dpi_npu_rpc(&h, AIROHA_NPU_DPI_CMD_RESET_STATS,
				 NULL, 0, NULL, 0, NULL, &st);
		if (rc == 0 && st != DPI_NPU_RPC_OK)
			rc = -EIO;
		dpi_npu_release(&h);
	}
	host_batches_sent = 0;
	host_events_sent = 0;
	host_rpc_errors = 0;
	mutex_unlock(&dpi_npu_ops_lock);
	return rc;
}

ssize_t dpi_npu_offload_write(struct file *file, const char __user *ubuf,
			      size_t count, loff_t *ppos)
{
	char *kbuf, *p, *line;
	int ret = 0;

	if (count == 0 || count > 1024)
		return -EINVAL;
	if (READ_ONCE(dpi_npu_stopping))
		return -ESHUTDOWN;

	kbuf = memdup_user_nul(ubuf, count);
	if (IS_ERR(kbuf))
		return PTR_ERR(kbuf);

	p = kbuf;
	while ((line = strsep(&p, "\n")) != NULL) {
		line = strim(line);
		if (!*line || *line == '#')
			continue;

		if (strncmp(line, "enable", 6) == 0 &&
		    (line[6] == ' ' || line[6] == '\t')) {
			unsigned int val = 0;

			if (kstrtouint(strim(line + 7), 10, &val) || val > 1) {
				ret = -EINVAL;
				break;
			}
			WRITE_ONCE(npu_offload_enabled, val != 0);
			if (val)
				dpi_npu_schedule_rule_sync();
		} else if (strcmp(line, "sync-rules") == 0) {
			ret = dpi_npu_sync_rules_now();
			if (ret)
				break;
		} else if (strcmp(line, "reset-stats") == 0) {
			ret = dpi_npu_reset_stats();
			if (ret)
				break;
		} else if (strcmp(line, "selftest") == 0) {
			ret = dpi_npu_run_selftest();
			if (ret)
				break;
		} else {
			ret = -EINVAL;
			break;
		}
	}

	kfree(kbuf);
	return ret ? ret : (ssize_t)count;
}

int dpi_npu_init(void)
{
	WRITE_ONCE(dpi_npu_stopping, false);
	INIT_DELAYED_WORK(&dpi_npu_audit_work, dpi_npu_audit_work_fn);
	INIT_DELAYED_WORK(&dpi_npu_sync_work, dpi_npu_sync_work_fn);
	schedule_delayed_work(&dpi_npu_sync_work,
			      msecs_to_jiffies(DPI_NPU_BOOT_SYNC_DELAY_MS));
	return 0;
}

void dpi_npu_exit(void)
{
	WRITE_ONCE(dpi_npu_stopping, true);
	cancel_delayed_work_sync(&dpi_npu_audit_work);
	cancel_delayed_work_sync(&dpi_npu_sync_work);
}
