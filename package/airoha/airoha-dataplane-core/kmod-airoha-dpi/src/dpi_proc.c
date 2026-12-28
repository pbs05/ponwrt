// SPDX-License-Identifier: GPL-2.0-only
#include <linux/kernel.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/uaccess.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/etherdevice.h>
#include <linux/inet.h>
#include <linux/jiffies.h>
#include <net/net_namespace.h>
#include <net/netfilter/nf_conntrack.h>
#include <net/netfilter/nf_conntrack_core.h>
#include <net/netfilter/nf_conntrack_zones.h>
#include <net/netfilter/nf_flow_table.h>
#include "airoha-dpi.h"

extern int dpi_set_wan_devs(const char *spec);
extern void dpi_format_wan_devs(char *buf, size_t buf_sz);

static struct proc_dir_entry *dpi_proc_dir;
static struct dpi_ruleset *staged_rs;

void dpi_ruleset_free(struct dpi_ruleset *rs)
{
	if (!rs)
		return;
	kvfree(rs->doms);
	kvfree(rs->sigs);
	kvfree(rs->exempts);
	kvfree(rs->staged_apps);
	kvfree(rs);
}

static void dpi_ruleset_free_rcu(struct rcu_head *rcu)
{
	struct dpi_ruleset *rs = container_of(rcu, struct dpi_ruleset, rcu);

	dpi_ruleset_free(rs);
}

static struct dpi_ruleset *dpi_ruleset_alloc(void)
{
	struct dpi_ruleset *rs;
	u32 i;

	rs = kvzalloc(sizeof(*rs), GFP_KERNEL);
	if (!rs)
		return NULL;
	rs->doms = kvcalloc(DPI_MAX_DOM_RULES, sizeof(*rs->doms), GFP_KERNEL);
	rs->sigs = kvcalloc(DPI_MAX_SIG_RULES, sizeof(*rs->sigs), GFP_KERNEL);
	rs->exempts = kvcalloc(DPI_MAX_EXEMPT, sizeof(*rs->exempts), GFP_KERNEL);
	rs->staged_apps = kvcalloc(DPI_MAX_APPS, sizeof(*rs->staged_apps), GFP_KERNEL);
	if (!rs->doms || !rs->sigs || !rs->exempts || !rs->staged_apps) {
		dpi_ruleset_free(rs);
		return NULL;
	}
	rs->staged_app_mark = READ_ONCE(dpi_app_count);
	for (i = 0; i < DPI_DOM_HASH_BUCKETS; i++)
		INIT_HLIST_HEAD(&rs->dom_ht[i]);
	return rs;
}

static int dpi_hex_val(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return 10 + (c - 'a');
	if (c >= 'A' && c <= 'F')
		return 10 + (c - 'A');
	return -1;
}

/* Parse hex string into bytes; "-" means empty. */
static int dpi_parse_hex_bytes(const char *s, u8 *out, size_t max_len)
{
	size_t slen, i, n = 0;

	if (!s || strcmp(s, "-") == 0)
		return 0;
	slen = strlen(s);
	if (slen & 1)
		return -EINVAL;
	for (i = 0; i < slen && n < max_len; i += 2) {
		int hi = dpi_hex_val(s[i]);
		int lo = dpi_hex_val(s[i + 1]);

		if (hi < 0 || lo < 0)
			return -EINVAL;
		out[n++] = (u8)((hi << 4) | lo);
	}
	return (int)n;
}

/* Parse byte checks like "00:33|01:66|02:00" or "-" for none. */
static int dpi_parse_byte_checks(const char *s, struct dpi_byte_check *out, u8 max_cnt)
{
	const char *p = s;
	u8 cnt = 0;

	if (!s || strcmp(s, "-") == 0)
		return 0;

	while (*p && cnt < max_cnt) {
		unsigned int off = 0, val = 0;
		const char *sep;
		int consumed = 0;

		if (sscanf(p, "%x:%x%n", &off, &val, &consumed) < 2 || consumed <= 0)
			return -EINVAL;
		if (off >= DPI_PAYLOAD_CAP || val > 0xff)
			return -EINVAL;
		out[cnt].offset = (u16)off;
		out[cnt].value = (u8)val;
		cnt++;
		p += consumed;
		sep = (*p == '|' || *p == ',') ? p + 1 : NULL;
		if (!sep)
			break;
		p = sep;
	}
	return cnt;
}

/* --- /proc/airoha_dpi/status --- */
static int status_show(struct seq_file *m, void *v)
{
	const struct dpi_ruleset *rs;
	u32 n_doms = 0, n_sigs = 0, n_ex = 0;
	u32 n_bdoms = 0, n_bsigs = 0, bgrp_mask = 0;
	u32 g;
	char wan_devs[128];

	rcu_read_lock();
	rs = rcu_dereference(dpi_active_rs);
	if (rs) {
		n_doms = rs->n_doms;
		n_sigs = rs->n_sigs +
			 ((rs->proto_udp_grp || rs->proto_udp_blocked) ? 1U : 0U) +
			 ((rs->proto_tcp_grp || rs->proto_tcp_blocked) ? 1U : 0U);
		n_ex = rs->n_exempts;
		n_bdoms = rs->n_blocked_doms;
		n_bsigs = rs->n_blocked_sigs;
		bgrp_mask = rs->block_grp_mask;
	}
	rcu_read_unlock();

	seq_printf(m, "enabled=%u\n", READ_ONCE(dpi_cfg.enabled) ? 1 : 0);
	seq_printf(m, "anti_bt=%u\n", READ_ONCE(dpi_cfg.anti_bt) ? 1 : 0);
	seq_printf(m, "audit_enabled=%u\n", READ_ONCE(dpi_cfg.audit_enabled) ? 1 : 0);
	seq_printf(m, "audit_quic=%u\n", READ_ONCE(dpi_cfg.audit_quic) ? 1 : 0);
	seq_printf(m, "audit_dns=%u\n", READ_ONCE(dpi_cfg.audit_dns) ? 1 : 0);
	seq_printf(m, "bt_cos=%u\n", READ_ONCE(dpi_cfg.bt_cos));
	seq_printf(m, "dpi_max_pkts=%u\n", READ_ONCE(dpi_cfg.dpi_max_pkts));
	seq_printf(m, "elephant_bytes=%u\n", READ_ONCE(dpi_cfg.elephant_bytes));
	seq_printf(m, "elephant_cos=%u\n", READ_ONCE(dpi_cfg.elephant_cos));
	seq_printf(m, "elephant_max_pkts=%u\n", READ_ONCE(dpi_cfg.elephant_max_pkts));
	seq_printf(m, "pps_guard_pps=%u\n", READ_ONCE(dpi_cfg.pps_guard_pps));
	seq_printf(m, "pps_guard_cos=%u\n", READ_ONCE(dpi_cfg.pps_guard_cos));
	seq_printf(m, "default_cos=%u\n", READ_ONCE(dpi_cfg.default_cos));
	dpi_format_wan_devs(wan_devs, sizeof(wan_devs));
	seq_printf(m, "wan_devs=%s\n", wan_devs);
	seq_printf(m, "dom_rules=%u\n", n_doms);
	seq_printf(m, "dom_cap=%u\n", DPI_MAX_DOM_RULES);
	seq_printf(m, "sig_rules=%u\n", n_sigs);
	seq_printf(m, "sig_cap=%u\n", DPI_MAX_SIG_RULES);
	seq_printf(m, "exempt_rules=%u\n", n_ex);
	seq_printf(m, "apps_count=%u\n", READ_ONCE(dpi_app_count));
	seq_printf(m, "apps_cap=%u\n", DPI_MAX_APPS);
	seq_printf(m, "flows_tracked=%u\n", READ_ONCE(dpi_flow_count));
	seq_printf(m, "audit_ring_count=%u\n", READ_ONCE(dpi_audit_count));
	seq_printf(m, "audit_ring_cap=%u\n", DPI_AUDIT_RING_SIZE);
	seq_printf(m, "pkts_inspected=%lld\n", atomic64_read(&dpi_st.pkts_inspected));
	seq_printf(m, "flows_classified=%lld\n", atomic64_read(&dpi_st.flows_classified));
	seq_printf(m, "sni_hits=%lld\n", atomic64_read(&dpi_st.sni_hits));
	seq_printf(m, "quic_hits=%lld\n", atomic64_read(&dpi_st.quic_hits));
	seq_printf(m, "http_hits=%lld\n", atomic64_read(&dpi_st.http_hits));
	seq_printf(m, "oaf_hits=%lld\n", atomic64_read(&dpi_st.oaf_hits));
	seq_printf(m, "bt_hits=%lld\n", atomic64_read(&dpi_st.bt_hits));
	seq_printf(m, "webrtc_p2p_hits=%lld\n", atomic64_read(&dpi_st.webrtc_p2p_hits));
	seq_printf(m, "p2p_swarm_hits=%lld\n", atomic64_read(&dpi_st.p2p_swarm_hits));
	seq_printf(m, "port_hits=%lld\n", atomic64_read(&dpi_st.port_hits));
	seq_printf(m, "elephant_hits=%lld\n", atomic64_read(&dpi_st.elephant_hits));
	seq_printf(m, "pps_guard_hits=%lld\n", atomic64_read(&dpi_st.pps_guard_hits));
	seq_printf(m, "manual_overrides=%lld\n", atomic64_read(&dpi_st.manual_overrides));
	seq_printf(m, "audit_events=%lld\n", atomic64_read(&dpi_st.audit_events));
	seq_printf(m, "block_supported=1\n");
	seq_printf(m, "mac_block_supported=1\n");
	seq_printf(m, "group_rate_supported=1\n");
	seq_printf(m, "host_limit_supported=1\n");
	{
		u32 hw_g0 = 0, hw_g1 = 0, hw_g2 = 0;

		dpi_hw_acnt_get_caps(&hw_g0, &hw_g1, &hw_g2);
		seq_printf(m, "hw_acnt_supported=%u\n",
			   (dpi_hw_acnt_g0_active() || dpi_hw_acnt_g2_active()) ? 1U : 0U);
		seq_printf(m, "hw_acnt_g0_slots=%u\n", hw_g0);
		seq_printf(m, "hw_acnt_g1_slots=%u\n", hw_g1);
		seq_printf(m, "hw_acnt_g2_slots=%u\n", hw_g2);
	}
	seq_printf(m, "ext_acnt_supported=1\n");
	seq_printf(m, "cdm4_bypass_flows=%lld\n",
		   atomic64_read(&dpi_cdm4_bypass_flows));
	seq_printf(m, "ext_acnt_pkts=%lld\n",
		   atomic64_read(&dpi_ext_acnt_pkts));
	seq_printf(m, "ext_acnt_bytes=%lld\n",
		   atomic64_read(&dpi_ext_acnt_bytes));
	seq_printf(m, "active_group_rates=%u\n", dpi_active_group_rate_count());
	seq_printf(m, "active_host_limits=%d\n", atomic_read(&dpi_host_lim_count));
	seq_printf(m, "blocked_dom_rules=%u\n", n_bdoms);
	seq_printf(m, "blocked_sig_rules=%u\n", n_bsigs);
	seq_printf(m, "blocked_mac_rules=%u\n", READ_ONCE(dpi_blocked_mac_count));
	seq_printf(m, "block_grp_mask=%u\n", bgrp_mask);
	seq_printf(m, "blocked_flows=%lld\n", atomic64_read(&dpi_st.blocked_flows));
	seq_printf(m, "blocked_pkts=%lld\n", atomic64_read(&dpi_st.blocked_pkts));
	seq_printf(m, "blocked_bytes=%lld\n", atomic64_read(&dpi_st.blocked_bytes));
	for (g = 1; g <= DPI_AUDIT_GRP_MAX; g++) {
		s64 bp = atomic64_read(&dpi_st.blocked_grp_pkts[g]);
		s64 bb = atomic64_read(&dpi_st.blocked_grp_bytes[g]);

		if (bp > 0 || bb > 0) {
			seq_printf(m, "bgrp_pkts_%u=%lld\n", g, bp);
			seq_printf(m, "bgrp_bytes_%u=%lld\n", g, bb);
		}
	}
	return 0;
}

static int status_open(struct inode *inode, struct file *file)
{
	return single_open(file, status_show, NULL);
}

static const struct proc_ops status_fops = {
	.proc_open = status_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* --- /proc/airoha_dpi/apps --- */
static int apps_show(struct seq_file *m, void *v)
{
	u32 i, cnt;

	spin_lock_bh(&dpi_apps_lock);
	cnt = dpi_apps ? dpi_app_count : 0;
	for (i = 1; i <= cnt && i < DPI_MAX_APPS; i++) {
		struct dpi_app_stat *a = &dpi_apps[i];
		s64 hits = atomic64_read(&a->hits);
		s64 bytes = atomic64_read(&a->bytes);
		s64 bpkts = atomic64_read(&a->blocked_pkts);
		s64 bbytes = atomic64_read(&a->blocked_bytes);

		if (hits == 0 && bytes == 0 && bpkts == 0)
			continue;
		seq_printf(m, "%u\t%s\t%s\t%d\t%s\t%lld\t%lld\t%u\t%lld\t%lld\n",
			   a->slot, a->app_id, a->app_name,
			   dpi_cos_to_user(a->cos), dpi_source_name(a->source),
			   hits, bytes, a->audit_grp, bpkts, bbytes);
	}
	spin_unlock_bh(&dpi_apps_lock);
	return 0;
}

static int apps_open(struct inode *inode, struct file *file)
{
	return single_open_size(file, apps_show, NULL, 65536);
}

static const struct proc_ops apps_fops = {
	.proc_open = apps_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* --- /proc/airoha_dpi/flows --- */
static int flows_show(struct seq_file *m, void *v)
{
	u32 bkt, emitted = 0;
	unsigned long now = jiffies;

	spin_lock_bh(&dpi_flow_lock);
	for (bkt = 0; bkt < DPI_FLOW_HASH_BUCKETS && emitted < DPI_MAX_DUMP_FLOWS; bkt++) {
		struct dpi_flow_entry *fe;

		hlist_for_each_entry(fe, &dpi_flow_ht[bkt], hnode) {
			char aid_buf[DPI_APP_ID_LEN] = "-";
			char aname_buf[DPI_APP_NAME_LEN] = "-";
			const char *aid = aid_buf;
			const char *aname = aname_buf;
			unsigned int age_s = jiffies_to_msecs(now - fe->last_jiffies) / 1000;

			if (dpi_apps && fe->app_slot > 0 && fe->app_slot < DPI_MAX_APPS) {
				spin_lock(&dpi_apps_lock);
				if (fe->app_slot <= dpi_app_count) {
					if (dpi_apps[fe->app_slot].app_id[0])
						strscpy(aid_buf, dpi_apps[fe->app_slot].app_id, sizeof(aid_buf));
					if (dpi_apps[fe->app_slot].app_name[0])
						strscpy(aname_buf, dpi_apps[fe->app_slot].app_name, sizeof(aname_buf));
				}
				spin_unlock(&dpi_apps_lock);
			}

			if (fe->key.family == AF_INET) {
				seq_printf(m, "4\t%u\t%pI4\t%u\t%pI4\t%u\t%d\t%s\t%s\t%s\t%s\t%u\t%llu\t%u\t0x%x\t%u\n",
					   fe->key.proto,
					   &fe->key.ip.v4.src, ntohs(fe->key.sport),
					   &fe->key.ip.v4.dst, ntohs(fe->key.dport),
					   dpi_cos_to_user(fe->cos), dpi_source_name(fe->source),
					   aid, aname,
					   fe->host[0] ? fe->host : "-",
					   fe->pkts, fe->bytes, fe->peak_pps,
					   fe->flags, age_s);
			} else {
				seq_printf(m, "6\t%u\t%pI6c\t%u\t%pI6c\t%u\t%d\t%s\t%s\t%s\t%s\t%u\t%llu\t%u\t0x%x\t%u\n",
					   fe->key.proto,
					   &fe->key.ip.v6.src, ntohs(fe->key.sport),
					   &fe->key.ip.v6.dst, ntohs(fe->key.dport),
					   dpi_cos_to_user(fe->cos), dpi_source_name(fe->source),
					   aid, aname,
					   fe->host[0] ? fe->host : "-",
					   fe->pkts, fe->bytes, fe->peak_pps,
					   fe->flags, age_s);
			}
			emitted++;
			if (emitted >= DPI_MAX_DUMP_FLOWS)
				break;
		}
	}
	spin_unlock_bh(&dpi_flow_lock);
	return 0;
}

static int flows_open(struct inode *inode, struct file *file)
{
	return single_open_size(file, flows_show, NULL, 65536);
}

static const struct proc_ops flows_fops = {
	.proc_open = flows_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* --- /proc/airoha_dpi/config --- */
static ssize_t config_write(struct file *file, const char __user *ubuf,
			    size_t count, loff_t *ppos)
{
	char *kbuf, *p, *line;

	if (count == 0 || count > 4096)
		return -EINVAL;
	kbuf = memdup_user_nul(ubuf, count);
	if (IS_ERR(kbuf))
		return PTR_ERR(kbuf);

	p = kbuf;
	while ((line = strsep(&p, "\n")) != NULL) {
		char *eq, *key, *val;
		unsigned int v;

		line = strim(line);
		if (!*line || *line == '#')
			continue;
		if (strcmp(line, "reset_stats") == 0) {
			dpi_reset_stats_all();
			continue;
		}
		if (strcmp(line, "reset_block_stats") == 0) {
			dpi_reset_block_stats();
			continue;
		}
		if (strcmp(line, "clear_flows") == 0) {
			dpi_clear_all_flows();
			continue;
		}
		if (strcmp(line, "clear_audit") == 0) {
			dpi_clear_audit_ring();
			continue;
		}
		if (strcmp(line, "flush_offload") == 0) {
			nf_flow_table_cleanup(NULL);
			continue;
		}

		eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq = '\0';
		key = strim(line);
		val = strim(eq + 1);
		if (strcmp(key, "wan_devs") == 0) {
			int ret = dpi_set_wan_devs(val);

			if (ret) {
				kfree(kbuf);
				return ret;
			}
			continue;
		}
		if (kstrtouint(val, 0, &v) != 0)
			continue;

		if (strcmp(key, "enabled") == 0)
			WRITE_ONCE(dpi_cfg.enabled, v != 0);
		else if (strcmp(key, "anti_bt") == 0)
			WRITE_ONCE(dpi_cfg.anti_bt, v != 0);
		else if (strcmp(key, "audit_enabled") == 0)
			WRITE_ONCE(dpi_cfg.audit_enabled, v != 0);
		else if (strcmp(key, "audit_quic") == 0)
			WRITE_ONCE(dpi_cfg.audit_quic, v != 0);
		else if (strcmp(key, "audit_dns") == 0)
			WRITE_ONCE(dpi_cfg.audit_dns, v != 0);
		else if (strcmp(key, "bt_cos") == 0 && v <= 7)
			WRITE_ONCE(dpi_cfg.bt_cos, (u8)v);
		else if (strcmp(key, "dpi_max_pkts") == 0 && v >= 2 && v <= 256)
			WRITE_ONCE(dpi_cfg.dpi_max_pkts, (u16)v);
		else if (strcmp(key, "elephant_bytes") == 0)
			WRITE_ONCE(dpi_cfg.elephant_bytes, v);
		else if (strcmp(key, "elephant_cos") == 0 && v <= 7)
			WRITE_ONCE(dpi_cfg.elephant_cos, (u8)v);
		else if (strcmp(key, "elephant_max_pkts") == 0 && v >= 16 && v <= 16384)
			WRITE_ONCE(dpi_cfg.elephant_max_pkts, (u16)v);
		else if (strcmp(key, "pps_guard_pps") == 0)
			WRITE_ONCE(dpi_cfg.pps_guard_pps, v);
		else if (strcmp(key, "pps_guard_cos") == 0 && v <= 7)
			WRITE_ONCE(dpi_cfg.pps_guard_cos, (u8)v);
		else if (strcmp(key, "default_cos") == 0 && v <= 7)
			WRITE_ONCE(dpi_cfg.default_cos, (u8)v);
	}

	kfree(kbuf);
	return count;
}

static const struct proc_ops config_fops = {
	.proc_open = status_open,
	.proc_read = seq_read,
	.proc_write = config_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* --- /proc/airoha_dpi/rules (transactional begin/dom/sig/exempt/commit) --- */
static int rules_handle_line(char *line)
{
	char *cmd = strsep(&line, " \t");

	if (!cmd || !*cmd || *cmd == '#')
		return 0;

	if (strcmp(cmd, "begin") == 0) {
		if (staged_rs) {
			dpi_rollback_staged_apps(staged_rs->staged_app_mark);
			dpi_ruleset_free(staged_rs);
			staged_rs = NULL;
		}
		staged_rs = dpi_ruleset_alloc();
		return staged_rs ? 0 : -ENOMEM;
	}

	if (strcmp(cmd, "abort") == 0) {
		if (staged_rs) {
			dpi_rollback_staged_apps(staged_rs->staged_app_mark);
			dpi_ruleset_free(staged_rs);
			staged_rs = NULL;
		}
		return 0;
	}

	if (strcmp(cmd, "commit") == 0) {
		static u32 commit_gen;
		struct dpi_ruleset *old, *new_rs;

		if (!staged_rs)
			return -EINVAL;
		new_rs = staged_rs;
		new_rs->gen = ++commit_gen;
		if (new_rs->gen == 0)
			new_rs->gen = ++commit_gen;
		old = rcu_dereference_protected(dpi_active_rs,
						lockdep_is_held(&dpi_rules_lock));
		dpi_commit_app_metadata(new_rs);
		rcu_assign_pointer(dpi_active_rs, new_rs);
		staged_rs = NULL;
		dpi_rebind_flows_ruleset(old, new_rs);
		if (old)
			call_rcu(&old->rcu, dpi_ruleset_free_rcu);
		return 0;
	}

	if (!staged_rs)
		return -EINVAL;

	/* bgrp <grp:1..31> (block an entire audit/dynamic group, e.g. category 1..10, BT 25, Elephant 26) */
	if (strcmp(cmd, "bgrp") == 0) {
		char *sgrp = strsep(&line, " \t");
		unsigned int grp = 0;

		if (!sgrp || kstrtouint(sgrp, 10, &grp) || grp == 0 || grp > DPI_AUDIT_GRP_MAX)
			return -EINVAL;
		staged_rs->block_grp_mask |= BIT(grp);
		return 0;
	}

	/* dom <cos> <app_id> <app_name_no_spaces> <domain> [audit_grp:0..31]
	 * bdom <app_id> <app_name_no_spaces> <domain> [audit_grp:0..31]
	 */
	if (strcmp(cmd, "dom") == 0 || strcmp(cmd, "bdom") == 0) {
		bool is_blk = (cmd[0] == 'b');
		char *scos = is_blk ? NULL : strsep(&line, " \t");
		char *aid = strsep(&line, " \t");
		char *aname = strsep(&line, " \t");
		char *dom = strsep(&line, " \t");
		char *sgrp = strsep(&line, " \t");
		unsigned int cos = is_blk ? DPI_COS_BLOCK : 0, grp = 0;
		size_t dlen, i;
		struct dpi_dom_rule *r;
		u16 slot;

		if ((!is_blk && !scos) || !aid || !aname || !dom)
			return -EINVAL;
		if (!is_blk && (kstrtouint(scos, 10, &cos) || (cos > 7 && cos != DPI_COS_AUDIT)))
			return -EINVAL;
		if (sgrp && *sgrp && (kstrtouint(sgrp, 10, &grp) || grp > DPI_AUDIT_GRP_MAX))
			grp = 0;
		if (staged_rs->n_doms >= DPI_MAX_DOM_RULES)
			return 0;

		dlen = strlen(dom);
		if (dlen < 3 || dlen >= DPI_HOST_LEN)
			return 0;
		slot = dpi_stage_app(staged_rs, aid, aname, (u8)cos, DPI_SRC_TLS_SNI, (u8)grp);
		r = &staged_rs->doms[staged_rs->n_doms];
		for (i = 0; i < dlen; i++) {
			char c = dom[i];

			r->domain[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
		}
		r->domain[dlen] = '\0';
		r->dom_len = (u8)dlen;
		r->cos = (u8)cos;
		r->audit_grp = (u8)grp;
		r->blocked = is_blk ? 1 : 0;
		r->app_slot = slot;
		r->hash = dpi_domain_hash(r->domain, dlen);
		hlist_add_head(&r->hnode,
			       &staged_rs->dom_ht[r->hash & (DPI_DOM_HASH_BUCKETS - 1)]);
		staged_rs->n_doms++;
		if (is_blk)
			staged_rs->n_blocked_doms++;
		return 0;
	}

	/* sig <cos> <app_id> <app_name> <proto:0|6|17> <pmin> <pmax> <min_len> <max_len> <bytes> <lit_hex> [audit_grp:0..31]
	 * bsig <app_id> <app_name> <proto:0|6|17> <pmin> <pmax> <min_len> <max_len> <bytes> <lit_hex> [audit_grp:0..31]
	 */
	if (strcmp(cmd, "sig") == 0 || strcmp(cmd, "bsig") == 0) {
		bool is_blk = (cmd[0] == 'b');
		char *f[10];
		char *sgrp;
		unsigned int cos = is_blk ? DPI_COS_BLOCK : 0, proto, pmin, pmax, minl, maxl, grp = 0;
		struct dpi_sig_rule *sr;
		int i, nb, nl;

		if (is_blk) {
			f[0] = NULL;
			for (i = 1; i < 10; i++) {
				f[i] = strsep(&line, " \t");
				if (!f[i])
					return -EINVAL;
			}
		} else {
			for (i = 0; i < 10; i++) {
				f[i] = strsep(&line, " \t");
				if (!f[i])
					return -EINVAL;
			}
		}
		sgrp = strsep(&line, " \t");
		if (sgrp && *sgrp && (kstrtouint(sgrp, 10, &grp) || grp > DPI_AUDIT_GRP_MAX))
			grp = 0;
		if ((!is_blk && (kstrtouint(f[0], 10, &cos) || (cos > 7 && cos != DPI_COS_AUDIT))) ||
		    kstrtouint(f[3], 10, &proto) ||
		    kstrtouint(f[4], 10, &pmin) || pmin > 65535 ||
		    kstrtouint(f[5], 10, &pmax) || pmax > 65535 ||
		    kstrtouint(f[6], 10, &minl) || minl > 65535 ||
		    kstrtouint(f[7], 10, &maxl) || maxl > 65535)
			return -EINVAL;
		if (staged_rs->n_sigs >= DPI_MAX_SIG_RULES)
			return 0;

		sr = &staged_rs->sigs[staged_rs->n_sigs];
		memset(sr, 0, sizeof(*sr));
		nb = dpi_parse_byte_checks(f[8], sr->bytes, DPI_MAX_BYTE_CHECKS);
		if (nb < 0)
			return nb;
		nl = dpi_parse_hex_bytes(f[9], sr->literal, DPI_MAX_LITERAL_LEN);
		if (nl < 0)
			return nl;

		/*
		 * Wildcard protocol-wide fallback rule (e.g. Global UDP Cap / Block):
		 * pmin==0 && pmax==0 && no payload/length checks -> store in O(1)
		 * ruleset fallback slots so critical ports & classified apps are exempt.
		 */
		if (pmin == 0 && pmax == 0 && minl == 0 && maxl == 0 && nb == 0 && nl == 0 &&
		    (proto == IPPROTO_UDP || proto == IPPROTO_TCP)) {
			u16 slot = dpi_stage_app(staged_rs, f[1], f[2], (u8)cos,
						 DPI_SRC_PORT_SIG, (u8)grp);

			if (proto == IPPROTO_UDP) {
				if (is_blk) {
					if (!staged_rs->proto_udp_blocked)
						staged_rs->n_blocked_sigs++;
					staged_rs->proto_udp_blocked = 1;
					staged_rs->proto_udp_app_slot = slot;
					staged_rs->proto_udp_grp = (u8)grp;
				} else if (!staged_rs->proto_udp_blocked && !staged_rs->proto_udp_grp && grp > 0) {
					staged_rs->proto_udp_grp = (u8)grp;
					staged_rs->proto_udp_app_slot = slot;
				}
			} else {
				if (is_blk) {
					if (!staged_rs->proto_tcp_blocked)
						staged_rs->n_blocked_sigs++;
					staged_rs->proto_tcp_blocked = 1;
					staged_rs->proto_tcp_app_slot = slot;
					staged_rs->proto_tcp_grp = (u8)grp;
				} else if (!staged_rs->proto_tcp_blocked && !staged_rs->proto_tcp_grp && grp > 0) {
					staged_rs->proto_tcp_grp = (u8)grp;
					staged_rs->proto_tcp_app_slot = slot;
				}
			}
			memset(sr, 0, sizeof(*sr));
			return 0;
		}

		sr->cos = (u8)cos;
		sr->audit_grp = (u8)grp;
		sr->blocked = is_blk ? 1 : 0;
		sr->is_limit = (!is_blk && strncmp(f[1], "lim_", 4) == 0) ? 1 : 0;
		sr->proto = (u8)proto;
		sr->port_min = (u16)pmin;
		sr->port_max = (u16)pmax;
		sr->min_len = (u16)minl;
		sr->max_len = (u16)maxl;
		sr->n_bytes = (u8)nb;
		sr->lit_len = (u8)nl;
		sr->app_slot = dpi_stage_app(staged_rs, f[1], f[2], (u8)cos,
					     (nb || nl) ? DPI_SRC_OAF_BYTES : DPI_SRC_PORT_SIG,
					     (u8)grp);
		staged_rs->n_sigs++;
		if (sr->is_limit && (sr->port_min || sr->port_max))
			staged_rs->n_limit_port_sigs++;
		if (is_blk)
			staged_rs->n_blocked_sigs++;
		return 0;
	}

	/* exempt <4|6> <ip> <prefix_len> */
	if (strcmp(cmd, "exempt") == 0) {
		char *sfam = strsep(&line, " \t");
		char *sip = strsep(&line, " \t");
		char *spfx = strsep(&line, " \t");
		unsigned int fam, pfx;
		struct dpi_exempt_rule *ex;

		if (!sfam || !sip || !spfx)
			return -EINVAL;
		if (kstrtouint(sfam, 10, &fam) || kstrtouint(spfx, 10, &pfx))
			return -EINVAL;
		if (staged_rs->n_exempts >= DPI_MAX_EXEMPT)
			return 0;

		ex = &staged_rs->exempts[staged_rs->n_exempts];
		if (fam == 4 && pfx <= 32) {
			if (!in4_pton(sip, -1, (u8 *)&ex->addr.v4, -1, NULL))
				return -EINVAL;
			ex->family = AF_INET;
			ex->prefix_len = (u8)pfx;
			staged_rs->n_exempts++;
			return 0;
		}
		if (fam == 6 && pfx <= 128) {
			if (!in6_pton(sip, -1, (u8 *)&ex->addr.v6, -1, NULL))
				return -EINVAL;
			ex->family = AF_INET6;
			ex->prefix_len = (u8)pfx;
			staged_rs->n_exempts++;
			return 0;
		}
		return -EINVAL;
	}

	return -EINVAL;
}

static ssize_t rules_write(struct file *file, const char __user *ubuf,
			   size_t count, loff_t *ppos)
{
	struct dpi_ruleset *before_rs, *after_rs;
	char *kbuf, *p, *line;
	u32 lines_done = 0;
	int ret = 0;

	if (count == 0 || count > 4U * 1024U * 1024U)
		return -EINVAL;
	kbuf = vmalloc(count + 1);
	if (!kbuf)
		return -ENOMEM;
	if (copy_from_user(kbuf, ubuf, count)) {
		vfree(kbuf);
		return -EFAULT;
	}
	kbuf[count] = '\0';

	mutex_lock(&dpi_rules_lock);
	before_rs = rcu_dereference_protected(dpi_active_rs,
					      lockdep_is_held(&dpi_rules_lock));
	p = kbuf;
	while ((line = strsep(&p, "\n")) != NULL) {
		line = strim(line);
		if (!*line || *line == '#')
			continue;
		ret = rules_handle_line(line);
		if (ret)
			break;
		if ((++lines_done & 0xffU) == 0)
			cond_resched();
	}
	after_rs = rcu_dereference_protected(dpi_active_rs,
					     lockdep_is_held(&dpi_rules_lock));
	mutex_unlock(&dpi_rules_lock);

	if (after_rs != before_rs)
		dpi_npu_schedule_rule_sync();

	vfree(kbuf);
	return ret ? ret : (ssize_t)count;
}

static const struct proc_ops rules_fops = {
	.proc_write = rules_write,
	.proc_lseek = noop_llseek,
};

/* --- /proc/airoha_dpi/reclassify --- */
/* Format: <4|6> <6|17> <src_ip> <sport> <dst_ip> <dport> <0..7|clear> */
static ssize_t reclassify_write(struct file *file, const char __user *ubuf,
				size_t count, loff_t *ppos)
{
	char kbuf[192], *p, *tok[7];
	unsigned int fam, proto, sport, dport, cos = 0;
	bool is_clear = false;
	struct nf_conntrack_tuple tuple, inv;
	struct nf_conntrack_tuple_hash *h;
	struct nf_conn *ct;
	struct dpi_tuple_key key;
	bool was_offloaded = false;
	int i;

	if (count == 0 || count >= sizeof(kbuf))
		return -EINVAL;
	if (copy_from_user(kbuf, ubuf, count))
		return -EFAULT;
	kbuf[count] = '\0';

	p = strim(kbuf);
	if (!*p)
		return count;
	for (i = 0; i < 7; i++) {
		tok[i] = strsep(&p, " \t");
		if (!tok[i] || !*tok[i])
			return -EINVAL;
	}
	if (kstrtouint(tok[0], 10, &fam) ||
	    kstrtouint(tok[1], 10, &proto) ||
	    kstrtouint(tok[3], 10, &sport) || sport > 65535 ||
	    kstrtouint(tok[5], 10, &dport) || dport > 65535)
		return -EINVAL;
	if (proto != IPPROTO_TCP && proto != IPPROTO_UDP)
		return -EINVAL;
	if (strcmp(tok[6], "clear") == 0) {
		is_clear = true;
	} else if (kstrtouint(tok[6], 10, &cos) || cos > 7) {
		return -EINVAL;
	}

	memset(&tuple, 0, sizeof(tuple));
	memset(&key, 0, sizeof(key));
	tuple.dst.protonum = (u8)proto;
	tuple.dst.dir = IP_CT_DIR_ORIGINAL;
	tuple.src.u.all = htons((u16)sport);
	tuple.dst.u.all = htons((u16)dport);

	if (fam == 4) {
		tuple.src.l3num = NFPROTO_IPV4;
		if (!in4_pton(tok[2], -1, (u8 *)&tuple.src.u3.ip, -1, NULL) ||
		    !in4_pton(tok[4], -1, (u8 *)&tuple.dst.u3.ip, -1, NULL))
			return -EINVAL;
		key.family = AF_INET;
		key.ip.v4.src = tuple.src.u3.ip;
		key.ip.v4.dst = tuple.dst.u3.ip;
	} else if (fam == 6) {
		tuple.src.l3num = NFPROTO_IPV6;
		if (!in6_pton(tok[2], -1, (u8 *)&tuple.src.u3.in6, -1, NULL) ||
		    !in6_pton(tok[4], -1, (u8 *)&tuple.dst.u3.in6, -1, NULL))
			return -EINVAL;
		key.family = AF_INET6;
		key.ip.v6.src = tuple.src.u3.in6;
		key.ip.v6.dst = tuple.dst.u3.in6;
	} else {
		return -EINVAL;
	}
	key.proto = (u8)proto;
	key.sport = htons((u16)sport);
	key.dport = htons((u16)dport);

	h = nf_conntrack_find_get(&init_net, &nf_ct_zone_dflt, &tuple);
	if (!h) {
		if (nf_ct_invert_tuple(&inv, &tuple))
			h = nf_conntrack_find_get(&init_net, &nf_ct_zone_dflt, &inv);
	}
	if (!h)
		return -ENOENT;

	ct = nf_ct_tuplehash_to_ctrack(h);
	was_offloaded = test_bit(IPS_OFFLOAD_BIT, &ct->status);

	/* Sync our flow table metadata first so active policy blocks are never bypassed */
	{
		const struct nf_conntrack_tuple *ot = &ct->tuplehash[IP_CT_DIR_ORIGINAL].tuple;
		struct dpi_tuple_key okey;
		struct dpi_flow_entry *fe;
		bool is_blocked = false;
		bool oom_err = false;
		u32 khash;

		memset(&okey, 0, sizeof(okey));
		okey.proto = ot->dst.protonum;
		okey.sport = ot->src.u.all;
		okey.dport = ot->dst.u.all;
		if (ot->src.l3num == NFPROTO_IPV4) {
			okey.family = AF_INET;
			okey.ip.v4.src = ot->src.u3.ip;
			okey.ip.v4.dst = ot->dst.u3.ip;
		} else {
			okey.family = AF_INET6;
			okey.ip.v6.src = ot->src.u3.in6;
			okey.ip.v6.dst = ot->dst.u3.in6;
		}
		khash = dpi_tuple_hash(&okey);
		/*
		 * Perform flow-table update and lock-free ct->mark update together under
		 * dpi_flow_lock so a concurrent ruleset commit cannot race DPI_MARK_DONE.
		 */
		{
			bool rs_has_blocks = false;
			const struct dpi_ruleset *active_rs;

			rcu_read_lock();
			active_rs = rcu_dereference(dpi_active_rs);
			rs_has_blocks = dpi_ruleset_has_blocks(active_rs) ||
					(READ_ONCE(dpi_blocked_mac_count) > 0);
			rcu_read_unlock();

			spin_lock_bh(&dpi_flow_lock);
			{
				u32 cur_mark = 0;
				bool ct_blocked = false;
#ifdef CONFIG_NF_CONNTRACK_MARK
				cur_mark = READ_ONCE(ct->mark);
				ct_blocked = rs_has_blocks &&
					     dpi_ct_is_blocked_mark(cur_mark) &&
					     (dpi_ct_blocked_epoch(cur_mark) == READ_ONCE(dpi_block_epoch));
#endif
				fe = dpi_flow_lookup_locked(&okey, khash);
				is_blocked = (fe && (fe->flags & DPI_FFLAG_ANY_BLOCKED)) || ct_blocked;

			if (!is_clear && is_blocked) {
				/* Never allow reclassify to overwrite or unblock a blocked flow */
			} else if (!is_clear) {
				if (!fe)
					fe = dpi_flow_upsert_locked(&okey, khash);
				if (!fe) {
					oom_err = true;
				} else {
					bool l7_done = !!(fe->flags & (DPI_FFLAG_DONE | DPI_FFLAG_L7_SEEN)) ||
						       fe->host[0] != '\0';
					bool flow_limited = dpi_grp_is_rate_limited(fe->audit_grp) ||
							    (fe->has_mac && dpi_host_mac_is_limited(fe->lan_mac));
					u32 set_bits = DPI_MARK_MANUAL | DPI_MARK_COS_VALID |
						       ((cos & 0x7U) << DPI_MARK_COS_SHIFT);
					u32 clr_bits = DPI_MARK_COS_MASK | DPI_MARK_BT;

					fe->cos = (u8)cos;
					fe->manual_cos = (u8)cos;
					fe->source = DPI_SRC_MANUAL;
					fe->flags |= DPI_FFLAG_MANUAL | DPI_FFLAG_COS_VALID;
					fe->flags &= ~DPI_FFLAG_BT;
					if (l7_done && !flow_limited) {
						fe->flags |= DPI_FFLAG_DONE | DPI_FFLAG_L7_SEEN;
						set_bits |= DPI_MARK_DONE;
					} else if (l7_done) {
						fe->flags |= DPI_FFLAG_L7_SEEN;
						fe->flags &= ~DPI_FFLAG_DONE;
						clr_bits |= DPI_MARK_DONE;
					} else {
						/* Pre-handshake pin: defer DPI_MARK_DONE until L7 check */
						fe->flags &= ~DPI_FFLAG_DONE;
						clr_bits |= DPI_MARK_DONE;
					}
					fe->last_jiffies = jiffies;
					dpi_ct_mark_update(ct, set_bits, clr_bits);
				}
			} else if (fe) {
				fe->flags &= ~(DPI_FFLAG_MANUAL | DPI_FFLAG_COS_VALID);
				fe->manual_cos = DPI_COS_AUDIT;
				if (!is_blocked) {
					fe->cos = DPI_COS_AUDIT;
					fe->source = DPI_SRC_NONE;
				}
				fe->last_jiffies = jiffies;
				if (is_blocked) {
					/* Preserve persistent DPI_MARK_BLOCKED_VAL while stripping MANUAL */
					dpi_ct_mark_update(ct,
							   DPI_MARK_BLOCKED_VAL(READ_ONCE(dpi_block_epoch)),
							   DPI_MARK_BLOCKED_MASK | DPI_MARK_MANUAL);
				} else {
					bool flow_limited = dpi_grp_is_rate_limited(fe->audit_grp) ||
							    (fe->has_mac && dpi_host_mac_is_limited(fe->lan_mac));
					u32 set_b = ((fe->flags & DPI_FFLAG_L7_SEEN) && !flow_limited) ?
						    DPI_MARK_DONE : 0;
					u32 clr_b = DPI_MARK_MANUAL | DPI_MARK_COS_VALID |
						    DPI_MARK_COS_MASK |
						    (flow_limited ? DPI_MARK_DONE : 0);

					dpi_ct_mark_update(ct, set_b, clr_b);
				}
			} else if (is_blocked) {
				/* Evicted blocked flow: strip MANUAL only, keep DPI_MARK_BLOCKED_VAL */
				dpi_ct_mark_update(ct, 0, DPI_MARK_MANUAL);
			} else {
				/* is_clear && !fe && !is_blocked: clear manual override mark bits on ct */
				dpi_ct_mark_update(ct, 0,
						   DPI_MARK_MANUAL | DPI_MARK_COS_VALID | DPI_MARK_COS_MASK);
			}
			}
			spin_unlock_bh(&dpi_flow_lock);
		}

		if (oom_err) {
			nf_ct_put(ct);
			return -ENOMEM;
		}
		if (is_blocked && !is_clear) {
			nf_ct_put(ct);
			return -EPERM;
		}
	}

	nf_ct_put(ct);
	atomic64_inc(&dpi_st.manual_overrides);

	/*
	 * If already offloaded to hardware flowtable, flush so the next
	 * packet re-enters forward once and re-installs with the updated CoS.
	 */
	if (was_offloaded)
		nf_flow_table_cleanup(NULL);

	return count;
}

static const struct proc_ops reclassify_fops = {
	.proc_write = reclassify_write,
	.proc_lseek = noop_llseek,
};

/* --- /proc/airoha_dpi/audit_log (newest-first cursor over ring, no bulk lock copy) --- */
struct audit_log_cursor {
	u64 start_head;
	u32 total;
	struct dpi_audit_event cur;
};

static void *audit_log_fetch(struct audit_log_cursor *cur, loff_t pos)
{
	u64 target_seq;
	bool ok = false;

	if (!cur || pos < 0 || (u64)pos >= cur->total)
		return NULL;

	target_seq = cur->start_head - (u64)pos;

	spin_lock_bh(&dpi_audit_lock);
	if (dpi_audit_ring && dpi_audit_count > 0 &&
	    target_seq > 0 && target_seq <= dpi_audit_next_seq &&
	    (dpi_audit_next_seq - target_seq) < (u64)dpi_audit_count) {
		const struct dpi_audit_event *src =
			&dpi_audit_ring[(target_seq - 1) & DPI_AUDIT_RING_MASK];

		if (src->seq == target_seq) {
			cur->cur = *src;
			ok = true;
		}
	}
	spin_unlock_bh(&dpi_audit_lock);

	return ok ? &cur->cur : NULL;
}

static void *audit_log_seq_start(struct seq_file *m, loff_t *pos)
{
	return audit_log_fetch(m->private, *pos);
}

static void *audit_log_seq_next(struct seq_file *m, void *v, loff_t *pos)
{
	(*pos)++;
	return audit_log_fetch(m->private, *pos);
}

static void audit_log_seq_stop(struct seq_file *m, void *v)
{
}

static int audit_log_seq_show(struct seq_file *m, void *v)
{
	const struct dpi_audit_event *e = v;
	char mac_buf[20];

	if (e->has_mac)
		scnprintf(mac_buf, sizeof(mac_buf), "%pM", e->lan_mac);
	else
		strscpy(mac_buf, "-", sizeof(mac_buf));

	if (e->family == AF_INET) {
		seq_printf(m, "%llu\t%lld\t4\t%u\t%pI4\t%u\t%pI4\t%u\t%s\t%d\t%s\t%u\t%s\t%s\t%s\t%llu\n",
			   e->seq, e->ts_sec, e->proto,
			   &e->ip.v4.src, ntohs(e->sport),
			   &e->ip.v4.dst, ntohs(e->dport),
			   mac_buf, dpi_cos_to_user(e->cos), dpi_source_name(e->source),
			   e->audit_grp,
			   e->app_id[0] ? e->app_id : "-",
			   e->app_name[0] ? e->app_name : "-",
			   e->host[0] ? e->host : "-",
			   e->bytes);
	} else {
		seq_printf(m, "%llu\t%lld\t6\t%u\t%pI6c\t%u\t%pI6c\t%u\t%s\t%d\t%s\t%u\t%s\t%s\t%s\t%llu\n",
			   e->seq, e->ts_sec, e->proto,
			   &e->ip.v6.src, ntohs(e->sport),
			   &e->ip.v6.dst, ntohs(e->dport),
			   mac_buf, dpi_cos_to_user(e->cos), dpi_source_name(e->source),
			   e->audit_grp,
			   e->app_id[0] ? e->app_id : "-",
			   e->app_name[0] ? e->app_name : "-",
			   e->host[0] ? e->host : "-",
			   e->bytes);
	}
	return 0;
}

static const struct seq_operations audit_log_seq_ops = {
	.start = audit_log_seq_start,
	.next = audit_log_seq_next,
	.stop = audit_log_seq_stop,
	.show = audit_log_seq_show,
};

#define DPI_AUDIT_MAX_READERS	8

static atomic_t audit_log_readers = ATOMIC_INIT(0);

static int audit_log_open(struct inode *inode, struct file *file)
{
	struct audit_log_cursor *cur;
	struct seq_file *m;
	int ret;

	if (atomic_inc_return(&audit_log_readers) > DPI_AUDIT_MAX_READERS) {
		atomic_dec(&audit_log_readers);
		return -EBUSY;
	}

	cur = kzalloc(sizeof(*cur), GFP_KERNEL);
	if (!cur) {
		atomic_dec(&audit_log_readers);
		return -ENOMEM;
	}

	spin_lock_bh(&dpi_audit_lock);
	cur->start_head = dpi_audit_next_seq;
	cur->total = dpi_audit_ring ?
		     min_t(u32, dpi_audit_count, DPI_AUDIT_RING_SIZE) : 0;
	spin_unlock_bh(&dpi_audit_lock);

	ret = seq_open(file, &audit_log_seq_ops);
	if (ret) {
		kfree(cur);
		atomic_dec(&audit_log_readers);
		return ret;
	}
	m = file->private_data;
	m->private = cur;
	return 0;
}

static int audit_log_release(struct inode *inode, struct file *file)
{
	struct seq_file *m = file->private_data;

	if (m && m->private) {
		kfree(m->private);
		m->private = NULL;
	}
	atomic_dec(&audit_log_readers);
	return seq_release(inode, file);
}

static const struct proc_ops audit_log_fops = {
	.proc_open = audit_log_open,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = audit_log_release,
};

/* --- /proc/airoha_dpi/blocked_macs (instant per-device silent blackhole MAC list) --- */
static int blocked_macs_show(struct seq_file *m, void *v)
{
	u32 i;

	spin_lock_bh(&dpi_flow_lock);
	for (i = 0; i < dpi_blocked_mac_count && i < DPI_MAX_BLOCKED_MACS; i++) {
		seq_printf(m, "%pM\t%llu\t%llu\n",
			   dpi_blocked_macs[i].mac,
			   dpi_blocked_macs[i].blocked_pkts,
			   dpi_blocked_macs[i].blocked_bytes);
	}
	spin_unlock_bh(&dpi_flow_lock);
	return 0;
}

static int blocked_macs_open(struct inode *inode, struct file *file)
{
	return single_open(file, blocked_macs_show, NULL);
}

static ssize_t blocked_macs_write(struct file *file, const char __user *ubuf,
				  size_t count, loff_t *ppos)
{
	u8 macs[DPI_MAX_BLOCKED_MACS][6];
	u32 n_macs = 0;
	char *kbuf, *p, *tok;

	if (count > 8192)
		return -EINVAL;
	if (count == 0) {
		dpi_set_blocked_macs(NULL, 0);
		return 0;
	}
	kbuf = memdup_user_nul(ubuf, count);
	if (IS_ERR(kbuf))
		return PTR_ERR(kbuf);

	p = kbuf;
	while ((tok = strsep(&p, " \t\r\n,;")) != NULL) {
		u8 m[6];

		tok = strim(tok);
		if (!*tok || *tok == '#')
			continue;
		if (strcmp(tok, "clear") == 0) {
			n_macs = 0;
			break;
		}
		if (!mac_pton(tok, m)) {
			kfree(kbuf);
			return -EINVAL;
		}
		if (n_macs < DPI_MAX_BLOCKED_MACS) {
			memcpy(macs[n_macs], m, 6);
			n_macs++;
		}
	}
	kfree(kbuf);

	dpi_set_blocked_macs(macs, n_macs);
	return (ssize_t)count;
}

static const struct proc_ops blocked_macs_fops = {
	.proc_open = blocked_macs_open,
	.proc_read = seq_read,
	.proc_write = blocked_macs_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static char *dpi_next_tok(char **p)
{
	char *s = *p, *tok;

	if (!s)
		return NULL;
	while (*s == ' ' || *s == '\t')
		s++;
	if (!*s) {
		*p = NULL;
		return NULL;
	}
	tok = strsep(&s, " \t");
	*p = s;
	return tok;
}

static int dpi_parse_mac_strict(const char *s, u8 mac[ETH_ALEN])
{
	if (!s || strlen(s) != 17 || !mac_pton(s, mac) || !is_valid_ether_addr(mac))
		return -EINVAL;
	return 0;
}

/* --- /proc/airoha_dpi/group_stats (per-group labels, counters & token-bucket limits) --- */
static int group_stats_show(struct seq_file *m, void *v)
{
	bool hw_g0 = dpi_hw_acnt_g0_active();
	u32 g;

	seq_printf(m, "engine=%s enabled=1 hw_acnt=%u groups=%u active_rates=%u\n",
		   hw_g0 ? "airoha_qdma_acnt" : "airoha_dpi_meter",
		   hw_g0 ? 1U : 0U,
		   DPI_AUDIT_GRP_MAX, dpi_active_group_rate_count());

	for (g = 1; g <= DPI_AUDIT_GRP_MAX; g++) {
		struct dpi_group_entry *e = &dpi_groups[g];
		char label[DPI_GROUP_LABEL_LEN];
		u32 ul_kbps, dl_kbps;
		u64 ul_pkts, ul_bytes, ul_drops;
		u64 dl_pkts, dl_bytes, dl_drops;

		spin_lock_bh(&e->lock);
		strscpy(label, e->label, sizeof(label));
		ul_kbps = e->ul_kbps;
		dl_kbps = e->dl_kbps;
		ul_pkts = e->ul_pkts + e->ext_ul_pkts;
		ul_bytes = e->ul_bytes + e->ext_ul_bytes;
		ul_drops = e->ul_drops;
		dl_pkts = e->dl_pkts + e->ext_dl_pkts;
		dl_bytes = e->dl_bytes + e->ext_dl_bytes;
		dl_drops = e->dl_drops;
		spin_unlock_bh(&e->lock);

		if (hw_g0) {
			u64 hw_pkts = 0, hw_bytes = 0;

			if (dpi_hw_acnt_read_all(0, (u16)(g - 1U),
						 &hw_pkts, &hw_bytes) == 0) {
				ul_pkts += hw_pkts;
				ul_bytes += hw_bytes;
			}
			hw_pkts = 0;
			hw_bytes = 0;
			if (dpi_hw_acnt_read_all(0, (u16)(31U + g - 1U),
						 &hw_pkts, &hw_bytes) == 0) {
				dl_pkts += hw_pkts;
				dl_bytes += hw_bytes;
			}
		}

		if (!label[0] && !ul_kbps && !dl_kbps &&
		    !ul_pkts && !ul_bytes && !ul_drops &&
		    !dl_pkts && !dl_bytes && !dl_drops)
			continue;

		seq_printf(m,
			   "grp=%u label=%s ul_kbps=%u dl_kbps=%u ul_pkts=%llu ul_bytes=%llu ul_drops=%llu dl_pkts=%llu dl_bytes=%llu dl_drops=%llu\n",
			   g, label[0] ? label : "-", ul_kbps, dl_kbps,
			   ul_pkts, ul_bytes, ul_drops,
			   dl_pkts, dl_bytes, dl_drops);
	}
	return 0;
}

static int group_stats_open(struct inode *inode, struct file *file)
{
	return single_open_size(file, group_stats_show, NULL, 8192);
}

static int group_stats_handle_line(char *line, u32 *teardown_grp_mask)
{
	char *cmd = dpi_next_tok(&line);

	if (!cmd || !*cmd || *cmd == '#')
		return 0;

	if (strcmp(cmd, "clear") == 0) {
		if (dpi_next_tok(&line))
			return -EINVAL;
		dpi_group_clear_all();
		return 0;
	}
	if (strcmp(cmd, "rate-clear") == 0) {
		if (dpi_next_tok(&line))
			return -EINVAL;
		dpi_group_clear_rates();
		return 0;
	}
	if (strcmp(cmd, "reset-counters") == 0) {
		if (dpi_next_tok(&line))
			return -EINVAL;
		dpi_group_reset_counters();
		return 0;
	}
	if (strcmp(cmd, "name") == 0) {
		char *sgrp = dpi_next_tok(&line);
		unsigned int grp = 0;

		if (!sgrp || kstrtouint(sgrp, 10, &grp) ||
		    grp == 0 || grp > DPI_AUDIT_GRP_MAX || !line)
			return -EINVAL;
		line = strim(line);
		if (!*line)
			return -EINVAL;
		dpi_group_set_label((u8)grp, line);
		return 0;
	}
	if (strcmp(cmd, "rate") == 0) {
		char *sgrp = dpi_next_tok(&line);
		char *sul = dpi_next_tok(&line);
		char *sdl = dpi_next_tok(&line);
		unsigned int grp = 0, ul = 0, dl = 0;

		if (!sgrp || !sul || !sdl || dpi_next_tok(&line))
			return -EINVAL;
		if (kstrtouint(sgrp, 10, &grp) || grp == 0 || grp > DPI_AUDIT_GRP_MAX ||
		    kstrtouint(sul, 10, &ul) || kstrtouint(sdl, 10, &dl))
			return -EINVAL;
		if (dpi_group_set_rate((u8)grp, ul, dl))
			*teardown_grp_mask |= BIT(grp);
		return 0;
	}

	return -EINVAL;
}

static ssize_t group_stats_write(struct file *file, const char __user *ubuf,
				 size_t count, loff_t *ppos)
{
	char *kbuf, *p, *line;
	u32 teardown_grp_mask = 0;
	int ret = 0;

	if (count == 0 || count > 16384)
		return -EINVAL;
	kbuf = memdup_user_nul(ubuf, count);
	if (IS_ERR(kbuf))
		return PTR_ERR(kbuf);

	p = kbuf;
	while ((line = strsep(&p, "\n")) != NULL) {
		line = strim(line);
		if (!*line || *line == '#')
			continue;
		ret = group_stats_handle_line(line, &teardown_grp_mask);
		if (ret)
			break;
	}
	kfree(kbuf);

	if (teardown_grp_mask)
		dpi_teardown_rate_limited_flows(teardown_grp_mask);

	return ret ? ret : (ssize_t)count;
}

static const struct proc_ops group_stats_fops = {
	.proc_open = group_stats_open,
	.proc_read = seq_read,
	.proc_write = group_stats_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* --- /proc/airoha_dpi/host_limits (per-host MAC token-bucket rate limits) --- */
static int host_limits_show(struct seq_file *m, void *v)
{
	u32 i, cnt = 0;

	spin_lock_bh(&dpi_host_lim_lock);
	for (i = 0; i < DPI_MAX_HOST_LIMITS; i++) {
		if (dpi_host_limits[i].used)
			cnt++;
	}
	seq_printf(m, "engine=airoha_dpi_host_limit max=%u count=%u\n",
		   DPI_MAX_HOST_LIMITS, cnt);
	for (i = 0; i < DPI_MAX_HOST_LIMITS; i++) {
		const struct dpi_host_limit_entry *h = &dpi_host_limits[i];

		if (!h->used)
			continue;
		seq_printf(m,
			   "slot=%u mac=%pM up_kbps=%u down_kbps=%u tx_pkts=%llu tx_bytes=%llu tx_drops=%llu rx_pkts=%llu rx_bytes=%llu rx_drops=%llu\n",
			   i, h->mac, h->up_kbps, h->down_kbps,
			   h->tx_pkts, h->tx_bytes, h->tx_drops,
			   h->rx_pkts, h->rx_bytes, h->rx_drops);
	}
	spin_unlock_bh(&dpi_host_lim_lock);
	return 0;
}

static int host_limits_open(struct inode *inode, struct file *file)
{
	return single_open_size(file, host_limits_show, NULL, 8192);
}

static int host_limits_handle_line(char *line, bool *need_teardown)
{
	char *cmd = dpi_next_tok(&line);

	if (!cmd || !*cmd || *cmd == '#')
		return 0;

	if (strcmp(cmd, "clear") == 0) {
		if (dpi_next_tok(&line))
			return -EINVAL;
		dpi_host_limits_clear();
		return 0;
	}
	if (strcmp(cmd, "reset-counters") == 0) {
		if (dpi_next_tok(&line))
			return -EINVAL;
		dpi_host_limits_reset_counters();
		return 0;
	}
	if (strcmp(cmd, "reset-mac") == 0) {
		char *smac = dpi_next_tok(&line);
		u8 mac[ETH_ALEN];

		if (!smac || dpi_next_tok(&line) || dpi_parse_mac_strict(smac, mac))
			return -EINVAL;
		dpi_host_limits_reset_mac(mac);
		return 0;
	}
	if (strcmp(cmd, "del") == 0) {
		char *smac = dpi_next_tok(&line);
		u8 mac[ETH_ALEN];

		if (!smac || dpi_next_tok(&line) || dpi_parse_mac_strict(smac, mac))
			return -EINVAL;
		dpi_host_limits_del(mac);
		return 0;
	}
	if (strcmp(cmd, "add") == 0) {
		char *smac = dpi_next_tok(&line);
		char *sup = dpi_next_tok(&line);
		char *sdown = dpi_next_tok(&line);
		u8 mac[ETH_ALEN];
		unsigned int up = 0, down = 0;
		bool td = false;
		int ret;

		if (!smac || !sup || !sdown || dpi_next_tok(&line))
			return -EINVAL;
		if (dpi_parse_mac_strict(smac, mac) ||
		    kstrtouint(sup, 10, &up) || kstrtouint(sdown, 10, &down))
			return -EINVAL;
		ret = dpi_host_limits_add(mac, up, down, &td);
		if (ret)
			return ret;
		if (td)
			*need_teardown = true;
		return 0;
	}

	return -EINVAL;
}

static ssize_t host_limits_write(struct file *file, const char __user *ubuf,
				 size_t count, loff_t *ppos)
{
	char *kbuf, *p, *line;
	bool need_teardown = false;
	int ret = 0;

	if (count == 0 || count > 16384)
		return -EINVAL;
	kbuf = memdup_user_nul(ubuf, count);
	if (IS_ERR(kbuf))
		return PTR_ERR(kbuf);

	p = kbuf;
	while ((line = strsep(&p, "\n")) != NULL) {
		line = strim(line);
		if (!*line || *line == '#')
			continue;
		ret = host_limits_handle_line(line, &need_teardown);
		if (ret)
			break;
	}
	kfree(kbuf);

	if (need_teardown)
		dpi_teardown_host_limited_flows();

	return ret ? ret : (ssize_t)count;
}

static const struct proc_ops host_limits_fops = {
	.proc_open = host_limits_open,
	.proc_read = seq_read,
	.proc_write = host_limits_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* --- /proc/airoha_dpi/hw_hosts (automatic 63-device QDMA ACNT_G2 + CPU stats) --- */
static int hw_hosts_show(struct seq_file *m, void *v)
{
	struct dpi_hw_host_entry *snap;
	bool hw_g2 = dpi_hw_acnt_g2_active();
	u32 i, cnt = 0;

	snap = kmalloc_array(DPI_HW_HOST_SLOTS, sizeof(*snap), GFP_KERNEL);
	if (!snap)
		return -ENOMEM;

	spin_lock_bh(&dpi_hw_hosts_lock);
	memcpy(snap, dpi_hw_hosts, sizeof(*snap) * DPI_HW_HOST_SLOTS);
	spin_unlock_bh(&dpi_hw_hosts_lock);

	for (i = 0; i < DPI_HW_HOST_SLOTS; i++) {
		if (snap[i].used)
			cnt++;
	}

	seq_printf(m, "engine=airoha_qdma_acnt_hosts hw_acnt=%u max=%u count=%u\n",
		   hw_g2 ? 1U : 0U, DPI_HW_HOST_SLOTS, cnt);

	for (i = 0; i < DPI_HW_HOST_SLOTS; i++) {
		u64 ul_pkts, ul_bytes, dl_pkts, dl_bytes;

		if (!snap[i].used)
			continue;

		ul_pkts = snap[i].cpu_ul_pkts + snap[i].ext_ul_pkts;
		ul_bytes = snap[i].cpu_ul_bytes + snap[i].ext_ul_bytes;
		dl_pkts = snap[i].cpu_dl_pkts + snap[i].ext_dl_pkts;
		dl_bytes = snap[i].cpu_dl_bytes + snap[i].ext_dl_bytes;

		if (hw_g2) {
			u64 hw_pkts = 0, hw_bytes = 0;

			if (dpi_hw_acnt_read_all(2, (u16)i,
						 &hw_pkts, &hw_bytes) == 0) {
				ul_pkts += hw_pkts;
				ul_bytes += hw_bytes;
			}
			hw_pkts = 0;
			hw_bytes = 0;
			if (dpi_hw_acnt_read_all(2, (u16)(DPI_HW_HOST_SLOTS + i),
						 &hw_pkts, &hw_bytes) == 0) {
				dl_pkts += hw_pkts;
				dl_bytes += hw_bytes;
			}
		}

		seq_printf(m,
			   "slot=%u mac=%pM ul_pkts=%llu ul_bytes=%llu dl_pkts=%llu dl_bytes=%llu\n",
			   i, snap[i].mac, ul_pkts, ul_bytes, dl_pkts, dl_bytes);
	}

	kfree(snap);
	return 0;
}

static int hw_hosts_open(struct inode *inode, struct file *file)
{
	return single_open_size(file, hw_hosts_show, NULL, 8192);
}

static int hw_hosts_handle_line(char *line)
{
	char *cmd = dpi_next_tok(&line);

	if (!cmd || !*cmd || *cmd == '#')
		return 0;

	if (strcmp(cmd, "clear") == 0) {
		if (dpi_next_tok(&line))
			return -EINVAL;
		dpi_hw_hosts_clear();
		return 0;
	}
	if (strcmp(cmd, "reset-counters") == 0) {
		if (dpi_next_tok(&line))
			return -EINVAL;
		dpi_hw_hosts_reset_counters();
		return 0;
	}

	return -EINVAL;
}

static ssize_t hw_hosts_write(struct file *file, const char __user *ubuf,
			      size_t count, loff_t *ppos)
{
	char *kbuf, *p, *line;
	int ret = 0;

	if (count == 0 || count > 4096)
		return -EINVAL;
	kbuf = memdup_user_nul(ubuf, count);
	if (IS_ERR(kbuf))
		return PTR_ERR(kbuf);

	p = kbuf;
	while ((line = strsep(&p, "\n")) != NULL) {
		line = strim(line);
		if (!*line || *line == '#')
			continue;
		ret = hw_hosts_handle_line(line);
		if (ret)
			break;
	}
	kfree(kbuf);

	return ret ? ret : (ssize_t)count;
}

static const struct proc_ops hw_hosts_fops = {
	.proc_open = hw_hosts_open,
	.proc_read = seq_read,
	.proc_write = hw_hosts_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

/* --- /proc/airoha_dpi/npu_offload (OpenNPU RV32 L7 DPI & Audit Aggregator) --- */
static int npu_offload_open(struct inode *inode, struct file *file)
{
	return single_open_size(file, dpi_npu_offload_show, NULL, 16384);
}

static const struct proc_ops npu_offload_fops = {
	.proc_open = npu_offload_open,
	.proc_read = seq_read,
	.proc_write = dpi_npu_offload_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

int dpi_proc_init(void)
{
	dpi_proc_dir = proc_mkdir("airoha_dpi", NULL);
	if (!dpi_proc_dir)
		return -ENOMEM;

	if (!proc_create("status", 0400, dpi_proc_dir, &status_fops) ||
	    !proc_create("apps", 0400, dpi_proc_dir, &apps_fops) ||
	    !proc_create("flows", 0400, dpi_proc_dir, &flows_fops) ||
	    !proc_create("audit_log", 0400, dpi_proc_dir, &audit_log_fops) ||
	    !proc_create("config", 0600, dpi_proc_dir, &config_fops) ||
	    !proc_create("rules", 0200, dpi_proc_dir, &rules_fops) ||
	    !proc_create("reclassify", 0200, dpi_proc_dir, &reclassify_fops) ||
	    !proc_create("blocked_macs", 0600, dpi_proc_dir, &blocked_macs_fops) ||
	    !proc_create("group_stats", 0600, dpi_proc_dir, &group_stats_fops) ||
	    !proc_create("host_limits", 0600, dpi_proc_dir, &host_limits_fops) ||
	    !proc_create("hw_hosts", 0600, dpi_proc_dir, &hw_hosts_fops) ||
	    !proc_create("npu_offload", 0600, dpi_proc_dir, &npu_offload_fops)) {
		remove_proc_subtree("airoha_dpi", NULL);
		dpi_proc_dir = NULL;
		return -ENOMEM;
	}
	return 0;
}

void dpi_proc_exit(void)
{
	if (dpi_proc_dir) {
		remove_proc_subtree("airoha_dpi", NULL);
		dpi_proc_dir = NULL;
	}

	mutex_lock(&dpi_rules_lock);
	if (staged_rs) {
		dpi_rollback_staged_apps(staged_rs->staged_app_mark);
		dpi_ruleset_free(staged_rs);
		staged_rs = NULL;
	}
	mutex_unlock(&dpi_rules_lock);
}
