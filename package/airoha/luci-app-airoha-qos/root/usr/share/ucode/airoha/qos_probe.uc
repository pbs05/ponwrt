// SPDX-License-Identifier: GPL-2.0-only
'use strict';

import * as qos from 'airoha.qos';

const ZERO_MAC = '00:00:00:00:00:00';

function parse_kv_line(line) {
	let out = {};
	for (let tok in split(trim(line), /\s+/)) {
		let eq = index(tok, '=');
		if (eq <= 0)
			continue;
		out[substr(tok, 0, eq)] = substr(tok, eq + 1);
	}
	return out;
}

function is_wifi_dev(name) {
	if (!name)
		return false;
	return match(name, /^(wlan|phy|ath|ra|rai|rax|apcli|wds|wifi)/) != null;
}

function is_local_or_loopback_ip(ip, router_ips) {
	if (!ip)
		return true;
	if (ip == '127.0.0.1' || ip == '::1' || substr(ip, 0, 4) == '127.')
		return true;
	if (router_ips && router_ips[ip])
		return true;
	return false;
}

function fmt_mbps(kbps) {
	if (kbps == null || kbps <= 0)
		return '0.00';
	return sprintf('%.2f', kbps / 1000.0);
}

function fmt_bytes(b) {
	if (b == null || b <= 0)
		return '0 B';
	if (b >= 1073741824)
		return sprintf('%.2f GiB', b / 1073741824.0);
	if (b >= 1048576)
		return sprintf('%.2f MiB', b / 1048576.0);
	if (b >= 1024)
		return sprintf('%.1f KiB', b / 1024.0);
	return `${b} B`;
}

function pad_r(s, w) {
	let str = '' + (s ?? '');
	while (length(str) < w)
		str += ' ';
	return str;
}

function pad_l(s, w) {
	let str = '' + (s ?? '');
	while (length(str) < w)
		str = ' ' + str;
	return str;
}

/**
 * Parse /sys/kernel/debug/<dev>.ethernet/state.
 */
export function parse_fe_state(text) {
	if (text == null || trim(text) == '')
		return {
			available: false, enabled: false, prepared: false,
			pon_attached: false, bindings: 0, error: 0,
			flows: 0, hash_entries: 0, counter_slots: 0,
			counted_flows: 0, activity_flows: 0,
			installs: 0, deletes: 0, rejected: 0, bridge_flows: 0
		};

	let kv = {};
	for (let line in split(text, '\n')) {
		let m = parse_kv_line(line);
		for (let k, v in m)
			kv[k] = v;
	}

	return {
		available: kv.available == '1',
		enabled: kv.enabled == '1',
		prepared: kv.prepared == '1',
		pon_attached: kv.pon_attached == '1',
		bindings: +(kv.bindings || 0),
		error: +(kv.error || 0),
		flows: +(kv.flows || 0),
		hash_entries: +(kv.hash_entries || 0),
		counter_slots: +(kv.counter_slots || 0),
		counted_flows: +(kv.counted_flows || 0),
		activity_flows: +(kv.activity_flows || 0),
		installs: +(kv.installs || 0),
		deletes: +(kv.deletes || 0),
		rejected: +(kv.rejected || 0),
		bridge_flows: +(kv.bridge_flows || 0)
	};
};

/**
 * Parse /sys/kernel/debug/<dev>.ethernet/flows.
 * Compatible with both legacy kernels (no hsrc/dst) and kernels exposing hsrc=%pM dst=%pM.
 */
export function parse_fe_flows(text) {
	let out = {
		available: text != null,
		total: 0,
		active: 0,
		deleting: 0,
		deepq_count: 0,
		pol1_bound: 0,
		pol1_host_bound: 0,
		pol2_bound: 0,
		has_mac_fields: false,
		deepq_violations: [],
		by_pair: {},
		by_pol1: {},
		by_pol2: {},
		flows: []
	};

	if (text == null || trim(text) == '')
		return out;

	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == '')
			continue;
		let toks = split(s, /\s+/);
		if (length(toks) < 6)
			continue;
		let kind = toks[0];
		if (kind != 'ipv4' && kind != 'ipv6' && kind != 'bridge')
			continue;

		let kv = {};
		for (let i = 1; i < length(toks); i++) {
			let eq = index(toks[i], '=');
			if (eq > 0)
				kv[substr(toks[i], 0, eq)] = substr(toks[i], eq + 1);
		}

		let rec = {
			kind,
			cookie: kv.cookie || '',
			in_dev: kv['in'] || '',
			out_dev: kv.out || '',
			hash: +(kv.hash || 0),
			counter: +(kv.counter || 0),
			cos: +(kv.cos || 0),
			cos_set: kv.cos_set == '1',
			proto: +(kv.proto || 0),
			packets: +(kv.packets || 0),
			bytes: +(kv.bytes || 0),
			learned: kv.learned == '1',
			deleting: kv.deleting == '1',
			pol: exists(kv, 'pol') ? +kv.pol : -1,
			pol_host: kv.host == '1',
			pol2: exists(kv, 'pol2') ? +kv.pol2 : -1,
			deepq: kv.deepq == '1',
			mce: exists(kv, 'mce') ? +kv.mce : -1,
			l3mc: kv.l3mc == '1',
			dual: exists(kv, 'dual') ? +kv.dual : -1,
			hsrc: exists(kv, 'hsrc') ? lc(kv.hsrc) : null,
			dst: exists(kv, 'dst') ? lc(kv.dst) : null
		};

		if (rec.hsrc != null || rec.dst != null)
			out.has_mac_fields = true;

		out.total++;
		if (rec.deleting) {
			out.deleting++;
			push(out.flows, rec);
			continue;
		}
		out.active++;

		let pair = `${rec.in_dev}->${rec.out_dev}`;
		out.by_pair[pair] = (out.by_pair[pair] || 0) + 1;

		if (rec.deepq)
			out.deepq_count++;
		if (rec.pol >= 0) {
			out.pol1_bound++;
			if (rec.pol_host)
				out.pol1_host_bound++;
			let pk = '' + rec.pol;
			out.by_pol1[pk] = (out.by_pol1[pk] || 0) + 1;
		}
		if (rec.pol2 > 0) {
			out.pol2_bound++;
			let p2k = '' + rec.pol2;
			out.by_pol2[p2k] = (out.by_pol2[p2k] || 0) + 1;
		}

		/*
		 * Critical Airoha AN7581 invariant: policing only executes on flows sent through the metered path.
		 */
		if ((rec.pol >= 0 || rec.pol2 > 0) && !rec.deepq)
			push(out.deepq_violations, rec);

		push(out.flows, rec);
	}

	return out;
};

/**
 * Parse /sys/kernel/debug/airoha_te/shaper.
 */
export function parse_shaper(text) {
	let out = {
		available: text != null && trim(text) != '',
		l2te_shaper_en: false,
		l3te_shaper_en: false,
		lan_dq_bufs: 0,
		ports: [],
		by_dev: {}
	};
	if (!out.available)
		return out;

	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == '')
			continue;
		let gm = match(s, /^l2te_glb=0x[0-9a-fA-F]+\s+\(shaper_en=([01])\)\s+l3te_glb=0x[0-9a-fA-F]+\s+\(shaper_en=([01])\)/);
		if (gm != null) {
			out.l2te_shaper_en = gm[1] == '1';
			out.l3te_shaper_en = gm[2] == '1';
			continue;
		}
		let bm = match(s, /(^|[ \t])lan_dq_bufs=([0-9]+)/);
		if (bm != null)
			out.lan_dq_bufs = +bm[2];

		let pm = match(s, /^port\[([0-9]+)\]\s+dev=(\S+)\s+tbf=(\S+)\s+ets=(\S+)/);
		if (pm != null) {
			let l2m = match(s, /l2te\(st=([0-9]+)\s+rate=([0-9]+)kbps\s+bs=([0-9]+)\)/);
			let l3m = match(s, /l3te_dq\[([0-9]+)\]\(st=([0-9]+)\s+rate=([0-9]+)kbps\s+bs=([0-9]+)\)/);
			let rec = {
				port: +pm[1],
				dev: pm[2],
				tbf: pm[3],
				ets: pm[4],
				l2te_st: l2m ? +l2m[1] : 0,
				l2te_kbps: l2m ? +l2m[2] : 0,
				l2te_bs: l2m ? +l2m[3] : 0,
				l3te_dq_idx: l3m ? +l3m[1] : -1,
				l3te_dq_st: l3m ? +l3m[2] : 0,
				l3te_dq_kbps: l3m ? +l3m[3] : 0,
				l3te_dq_bs: l3m ? +l3m[4] : 0
			};
			push(out.ports, rec);
			out.by_dev[rec.dev] = rec;
		}
	}

	return out;
};

/**
 * Parse `ip neigh show` output into bidirectional IP <-> MAC lookup tables.
 */
export function parse_ip_neigh(text) {
	let ip_to_mac = {};
	let mac_to_ips = {};
	let entries = [];
	if (text == null || trim(text) == '')
		return { ip_to_mac, mac_to_ips, entries };

	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == '')
			continue;
		let m = match(s, /^(\S+)\s+dev\s+(\S+)\s+lladdr\s+([0-9a-fA-F:]{17})\s+(\S+)/);
		if (m == null)
			continue;
		let ip = lc(m[1]);
		let dev = m[2];
		let mac = qos.normalize_mac(m[3]);
		let state = uc(m[4]);
		if (mac == null || state == 'FAILED' || state == 'INCOMPLETE')
			continue;
		ip_to_mac[ip] = mac;
		if (!mac_to_ips[mac])
			mac_to_ips[mac] = [];
		if (index(mac_to_ips[mac], ip) < 0)
			push(mac_to_ips[mac], ip);
		push(entries, { ip, dev, mac, state });
	}

	return { ip_to_mac, mac_to_ips, entries };
};

/**
 * Parse `nft list chain inet fw4 forward` to verify hardware flowtable offload hook
 * and detect common proxy/redirect hints.
 */
export function parse_nft_forward(text) {
	let out = {
		available: text != null && trim(text) != '',
		has_flow_offload: false,
		has_dpi_gate: false,
		flowtable_rules: [],
		ft_devices: [],
		proxy_hints: []
	};
	if (!out.available)
		return out;

	let fm = match(text, /flowtable\s+ft\s*\{[^}]*\bdevices\s*=\s*\{([^}]*)\}/);
	if (fm != null) {
		let dev_seen = {};
		for (let raw in split(fm[1], ',')) {
			let d = trim(replace(raw, /["']/g, ''));
			if (d != '' && !dev_seen[d]) {
				dev_seen[d] = true;
				push(out.ft_devices, d);
			}
		}
	}

	let hint_seen = {};
	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == '')
			continue;
		if (match(s, /(^|[ \t])flow[ \t]+add[ \t]+@/) != null) {
			out.has_flow_offload = true;
			push(out.flowtable_rules, s);
			if (index(s, 'airoha-qos:dpi-gate') >= 0)
				out.has_dpi_gate = true;
		}
		let hm = match(lc(s), /(clash|passwall|homeproxy|shadowsocks|tproxy|198\.18\.0\.0\/16)/);
		if (hm != null && !hint_seen[hm[1]]) {
			hint_seen[hm[1]] = true;
			push(out.proxy_hints, hm[1]);
		}
	}

	return out;
};

/**
 * Summarize hardware offload vs CPU software-only flows from /proc/net/nf_conntrack.
 * Groups counters globally, by client IP, and by client MAC (using ip_to_mac).
 */
export function parse_conntrack_offload(ct_text, ip_to_mac, opts) {
	let router_ips = (opts && opts.router_ips) || {};
	let out = {
		available: ct_text != null,
		total: 0,
		offloaded: 0,
		sw_only: 0,
		offloaded_bytes: 0,
		sw_only_bytes: 0,
		fakeip_sw: 0,
		by_ip: {},
		by_mac: {}
	};
	if (ct_text == null || ct_text == '')
		return out;

	function bump_bucket(map_obj, key, offloaded, bytes_total, flow_info) {
		if (!map_obj[key]) {
			map_obj[key] = {
				total: 0,
				offloaded: 0,
				sw_only: 0,
				offloaded_bytes: 0,
				sw_only_bytes: 0,
				fakeip_sw: 0,
				sample_sw: []
			};
		}
		let b = map_obj[key];
		b.total++;
		if (offloaded) {
			b.offloaded++;
			b.offloaded_bytes += bytes_total;
		} else {
			b.sw_only++;
			b.sw_only_bytes += bytes_total;
			if (flow_info.is_fakeip)
				b.fakeip_sw++;
			push(b.sample_sw, flow_info);
		}
	}

	for (let line in split(ct_text, '\n')) {
		let s = trim(line);
		if (s == '')
			continue;
		let parts = split(s, /\s+/);
		if (length(parts) < 10)
			continue;
		let proto_str = parts[2];
		if (proto_str != 'tcp' && proto_str != 'udp')
			continue;
		let state = (proto_str == 'tcp' && index(parts[5], '=') < 0) ? parts[5] : '';
		if (state == 'TIME_WAIT' || state == 'CLOSE' || state == 'LAST_ACK' || state == 'CLOSE_WAIT')
			continue;

		let src1 = null, dst1 = null, sp1 = 0, dp1 = 0;
		let pkts1 = 0, bytes1 = 0, pkts2 = 0, bytes2 = 0;
		let offloaded = false;
		let seen_src = 0, seen_pkts = 0, seen_bytes = 0;

		for (let i = 5; i < length(parts); i++) {
			let tok = parts[i];
			if (tok == '[HW_OFFLOAD]' || tok == '[OFFLOAD]') {
				offloaded = true;
				continue;
			}
			if (substr(tok, 0, 4) == 'src=') {
				if (seen_src == 0) src1 = lc(substr(tok, 4));
				seen_src++;
			} else if (substr(tok, 0, 4) == 'dst=') {
				if (seen_src == 1 && dst1 == null) dst1 = lc(substr(tok, 4));
			} else if (substr(tok, 0, 6) == 'sport=') {
				if (seen_src == 1 && sp1 == 0) sp1 = +substr(tok, 6);
			} else if (substr(tok, 0, 6) == 'dport=') {
				if (seen_src == 1 && dp1 == 0) dp1 = +substr(tok, 6);
			} else if (substr(tok, 0, 8) == 'packets=') {
				if (seen_pkts == 0) pkts1 = +substr(tok, 8);
				else if (seen_pkts == 1) pkts2 = +substr(tok, 8);
				seen_pkts++;
			} else if (substr(tok, 0, 6) == 'bytes=') {
				if (seen_bytes == 0) bytes1 = +substr(tok, 6);
				else if (seen_bytes == 1) bytes2 = +substr(tok, 6);
				seen_bytes++;
			}
		}

		if (!src1 || !dst1)
			continue;
		/* Exclude loopback and router-terminated traffic (not forwarded through FE). */
		if (is_local_or_loopback_ip(src1, router_ips) || is_local_or_loopback_ip(dst1, router_ips))
			continue;

		let bytes_total = bytes1 + bytes2;
		let pkts_total = pkts1 + pkts2;
		let is_fakeip = (substr(dst1, 0, 7) == '198.18.' || substr(dst1, 0, 7) == '198.19.');

		out.total++;
		if (offloaded) {
			out.offloaded++;
			out.offloaded_bytes += bytes_total;
		} else {
			out.sw_only++;
			out.sw_only_bytes += bytes_total;
			if (is_fakeip)
				out.fakeip_sw++;
		}

		let info = {
			proto: proto_str,
			src: src1,
			sport: sp1,
			dst: dst1,
			dport: dp1,
			packets: pkts_total,
			bytes: bytes_total,
			is_fakeip
		};

		let client_ip = null, client_mac = null;
		if (ip_to_mac && ip_to_mac[src1]) {
			client_ip = src1;
			client_mac = ip_to_mac[src1];
		} else if (ip_to_mac && ip_to_mac[dst1]) {
			client_ip = dst1;
			client_mac = ip_to_mac[dst1];
		} else {
			client_ip = src1;
		}

		if (client_ip)
			bump_bucket(out.by_ip, client_ip, offloaded, bytes_total, info);
		if (client_mac)
			bump_bucket(out.by_mac, client_mac, offloaded, bytes_total, info);
	}

	function trim_samples(map_obj) {
		for (let k, b in map_obj) {
			if (length(b.sample_sw) > 1)
				sort(b.sample_sw, (x, y) => y.bytes - x.bytes);
			if (length(b.sample_sw) > 5)
				b.sample_sw = slice(b.sample_sw, 0, 5);
		}
	}
	trim_samples(out.by_ip);
	trim_samples(out.by_mac);

	return out;
};

/**
 * Compute live throughput and drop deltas across two snapshots separated by elapsed_sec.
 */
export function compute_probe_deltas(snap0, snap1, elapsed_sec) {
	if (!snap0 || !snap1 || elapsed_sec == null || elapsed_sec <= 0)
		return null;

	let dt = elapsed_sec * 1.0;
	let out = {
		elapsed_sec: dt,
		te_pm: null,
		hosts_by_mac: {},
		audit_by_grp: {}
	};

	let pm0 = snap0.te_flow && snap0.te_flow.te_pm;
	let pm1 = snap1.te_flow && snap1.te_flow.te_pm;
	if (pm0 && pm1) {
		let d_pkts = pm1.pkts >= pm0.pkts ? (pm1.pkts - pm0.pkts) : 0;
		let d_pol = pm1.pol_drop >= pm0.pol_drop ? (pm1.pol_drop - pm0.pol_drop) : 0;
		let d_tail = pm1.tail_drop >= pm0.tail_drop ? (pm1.tail_drop - pm0.tail_drop) : 0;
		let d_wy = pm1.wred_y_drop >= pm0.wred_y_drop ? (pm1.wred_y_drop - pm0.wred_y_drop) : 0;
		let d_wg = pm1.wred_g_drop >= pm0.wred_g_drop ? (pm1.wred_g_drop - pm0.wred_g_drop) : 0;
		let d_ce = pm1.ce_mark >= pm0.ce_mark ? (pm1.ce_mark - pm0.ce_mark) : 0;
		out.te_pm = {
			pkts: d_pkts,
			pps: int(d_pkts / dt),
			pol_drop: d_pol,
			tail_drop: d_tail,
			wred_y_drop: d_wy,
			wred_g_drop: d_wg,
			ce_mark: d_ce
		};
	}

	let hp0_map = {};
	if (snap0.hostpol && snap0.hostpol.items) {
		for (let it in snap0.hostpol.items)
			hp0_map[it.mac] = it;
	}
	if (snap1.hostpol && snap1.hostpol.items) {
		for (let it1 in snap1.hostpol.items) {
			let it0 = hp0_map[it1.mac];
			if (!it0)
				continue;
			let d_rx = it1.rx_bytes >= it0.rx_bytes ? (it1.rx_bytes - it0.rx_bytes) : 0;
			let d_tx = it1.tx_bytes >= it0.tx_bytes ? (it1.tx_bytes - it0.tx_bytes) : 0;
			out.hosts_by_mac[it1.mac] = {
				rx_delta_bytes: d_rx,
				tx_delta_bytes: d_tx,
				ul_kbps: int((d_tx * 8.0) / dt / 1000.0),
				dl_kbps: int((d_rx * 8.0) / dt / 1000.0)
			};
		}
	}

	let au0_map = (snap0.audit_mib && snap0.audit_mib.by_grp) || {};
	let au1_groups = (snap1.audit_mib && snap1.audit_mib.groups) || [];
	for (let g1 in au1_groups) {
		let g0 = au0_map['' + g1.grp];
		if (!g0)
			continue;
		let d_ul = g1.ul_bytes >= g0.ul_bytes ? (g1.ul_bytes - g0.ul_bytes) : 0;
		let d_dl = g1.dl_bytes >= g0.dl_bytes ? (g1.dl_bytes - g0.dl_bytes) : 0;
		let d_ul_drop = g1.ul_drop >= g0.ul_drop ? (g1.ul_drop - g0.ul_drop) : 0;
		let d_dl_drop = g1.dl_drop >= g0.dl_drop ? (g1.dl_drop - g0.dl_drop) : 0;
		out.audit_by_grp['' + g1.grp] = {
			ul_delta_bytes: d_ul,
			dl_delta_bytes: d_dl,
			ul_kbps: int((d_ul * 8.0) / dt / 1000.0),
			dl_kbps: int((d_dl * 8.0) / dt / 1000.0),
			ul_drop: d_ul_drop,
			dl_drop: d_dl_drop
		};
	}

	return out;
};

/**
 * Parse `tc -s qdisc show dev <dev>` combining QoS's structured parser
 * with root qdisc kind detection (e.g., mq, fq_codel, noop blackhole).
 */
export function parse_tc_qdisc_probe(qdisc_raw) {
	let parsed = qos.parse_tc_qdisc(qdisc_raw);
	let root_kind = parsed.mode || 'none';
	if (qdisc_raw != null && trim('' + qdisc_raw) != '') {
		for (let raw_line in split('' + qdisc_raw, '\n')) {
			let m = match(trim(raw_line), /^qdisc[ \t]+([^ \t]+)[ \t]+[^ \t]+([ \t]+dev[ \t]+[^ \t]+)?[ \t]+root([ \t]|$)/);
			if (m != null) {
				let rk = lc(m[1]);
				if (rk == 'noop' || parsed.mode == 'none')
					root_kind = rk;
				break;
			}
		}
	}
	parsed.root_kind = root_kind;
	return parsed;
};

/**
 * Run automated QoS hardware-pipeline diagnostics from parsed telemetry snapshots.
 */
export function analyze_qos_probe(ctx) {
	let fe_state = ctx.fe_state || parse_fe_state(null);
	let fe_flows = ctx.fe_flows || parse_fe_flows(null);
	let hostpol = ctx.hostpol || qos.parse_hostpol(null);
	let te_flow = ctx.te_flow || qos.parse_te_flow(null);
	let audit_mib = ctx.audit_mib || qos.parse_audit_mib(null);
	let shaper = ctx.shaper || parse_shaper(null);
	let dpi_status = ctx.dpi_status || { available: false };
	let ppe_overview = ctx.ppe_overview || null;
	let airoha_qos_stats = ctx.airoha_qos_stats || qos.parse_airoha_qos_stats(null);
	let srcmac = ctx.srcmac || qos.parse_airoha_ppe_srcmac(null);
	let nft_forward = ctx.nft_forward || parse_nft_forward(null);
	let ct_offload = ctx.ct_offload || { available: false, total: 0, offloaded: 0, sw_only: 0, by_ip: {}, by_mac: {} };
	let neigh = ctx.neigh || { ip_to_mac: {}, mac_to_ips: {}, entries: [] };
	let tc_qdiscs = ctx.tc_qdiscs || {};
	let uci_global = ctx.uci_global || {};
	let uci_hosts = ctx.uci_hosts || [];
	let uci_ports = ctx.uci_ports || [];
	let uci_app_limits = ctx.uci_app_limits || [];
	let deltas = ctx.deltas || null;

	let router_mac_set = {};
	for (let rm in (ctx.router_macs || [])) {
		let nm = qos.normalize_mac(rm);
		if (nm)
			router_mac_set[nm] = true;
	}

	/* Resolve optional target filter (--mac / --ip) */
	let target = { mac: null, ip: null, ips: [] };
	if (ctx.target) {
		if (ctx.target.mac)
			target.mac = qos.normalize_mac(ctx.target.mac);
		if (ctx.target.ip) {
			target.ip = lc(trim('' + ctx.target.ip));
			if (!target.mac && neigh.ip_to_mac[target.ip])
				target.mac = neigh.ip_to_mac[target.ip];
		}
		if (target.mac && neigh.mac_to_ips[target.mac])
			target.ips = neigh.mac_to_ips[target.mac];
		if (target.ip && index(target.ips, target.ip) < 0)
			push(target.ips, target.ip);
	}

	let checks = [];
	function add_check(id, level, title, detail, hint) {
		push(checks, { id, level, title, detail, hint: hint || '' });
	}

	/* 1. Hardware offload state (Airoha PPE2 preferred; legacy FE fallback if present) */
	if (ppe_overview != null && (ppe_overview.ppe1_present || ppe_overview.ppe2_present)) {
		let ppe_cnt = +(ppe_overview.entries || 0);
		let sram = (ppe_overview.sram_entries != null && +ppe_overview.sram_entries > 0)
			? +ppe_overview.sram_entries
			: (ppe_overview.ppe2_present ? 16384 : 8192);
		let dram = (ppe_overview.dram_entries != null && +ppe_overview.dram_entries >= 0)
			? +ppe_overview.dram_entries
			: 16384;
		add_check('ppe_offload', 'pass', 'Airoha PPE2 hardware offload',
			`ppe1=${ppe_overview.ppe1_present ? 1 : 0} ppe2=${ppe_overview.ppe2_present ? 1 : 0} entries=${ppe_cnt} (SRAM ${sram} / DRAM ${dram})`);
	} else if (!fe_state.available) {
		add_check('fe_offload', 'warn', 'Airoha PPE2 hardware offload',
			'PPE2 overview unavailable (airoha-soc-ctl --json ppe overview returned no data)',
			'Ensure airoha-soc-ctl and Airoha Ethernet/PPE driver are installed.');
	} else if (!fe_state.enabled || fe_state.bindings == 0 || fe_state.error != 0) {
		add_check('fe_offload', 'fail', 'FE hardware offload',
			`enabled=${fe_state.enabled ? 1 : 0} bindings=${fe_state.bindings} error=${fe_state.error} flows=${fe_state.flows}`,
			'Hardware flow offload is inactive.');
	} else {
		add_check('fe_offload', 'pass', 'FE hardware offload',
			`enabled=1 bindings=${fe_state.bindings} flows=${fe_state.flows} installs=${fe_state.installs} rejected=${fe_state.rejected}`);
	}

	/* 2. fw4 forward flowtable rule & active WAN membership */
	if (nft_forward.available) {
		if (!nft_forward.has_flow_offload) {
			add_check('fw4_flowtable', 'fail', 'fw4 flowtable offload',
				'No `flow add @...` rule found in `inet fw4 forward`',
				'Enable Firewall Software/Hardware Flow Offloading so flows enter Airoha AN7581 FE.');
		} else {
			let gate = nft_forward.has_dpi_gate ? 'with dpi-gate' : 'standard';
			let wan_devs = [];
			if (type(ctx.wan_devs) == 'array') {
				for (let wd in ctx.wan_devs)
					if (wd && index(wan_devs, wd) < 0) push(wan_devs, wd);
			}
			if (ctx.wan_dev && index(wan_devs, ctx.wan_dev) < 0)
				push(wan_devs, ctx.wan_dev);
			let ft_devs = type(nft_forward.ft_devices) == 'array' ? nft_forward.ft_devices : [];
			let missing_wan = [];
			if (length(wan_devs) > 0 && length(ft_devs) > 0) {
				for (let wd in wan_devs) {
					if (index(ft_devs, wd) < 0)
						push(missing_wan, wd);
				}
			}
			if (length(missing_wan) > 0) {
				add_check('fw4_flowtable', 'warn', 'fw4 flowtable offload',
					`Active (${gate}), but active WAN device(s) missing from flowtable ft: ${join(', ', missing_wan)} (ft: ${join(', ', ft_devs)})`,
					'Ensure the active WAN device is assigned to the firewall wan zone so forwarded flows enter hardware offload.');
			} else {
				add_check('fw4_flowtable', 'pass', 'fw4 flowtable offload',
					`Active (${gate}, ${length(nft_forward.flowtable_rules)} rule(s))`);
			}
		}
	}

	/* 3. DeepQ policing invariant */
	if (fe_flows.available) {
		if (length(fe_flows.deepq_violations) > 0) {
			let pairs = {};
			for (let v in fe_flows.deepq_violations)
				pairs[`${v.in_dev}->${v.out_dev}`] = (pairs[`${v.in_dev}->${v.out_dev}`] || 0) + 1;
			let p_desc = join(', ', map(keys(pairs), (k) => `${k}(${pairs[k]})`));
			add_check('deepq_bypass', 'fail', 'L3QM DeepQ policing path',
				`${length(fe_flows.deepq_violations)} policed flow(s) missing deepq=1: ${p_desc}`,
				'Policed flows without deepq=1 bypass metering! Upgrade kernel with DeepQ policing fix.');
		} else {
			add_check('deepq_bypass', 'pass', 'L3QM DeepQ policing path',
				`0 violations (${fe_flows.pol1_bound} host, ${fe_flows.pol2_bound} group, ${fe_flows.deepq_count}/${fe_flows.active} deepq=1)`);
		}
	}

	/* 4. UCI vs live HW hostpol synchronization */
	let qos_enabled = qos.is_truthy(uci_global.enabled ?? '1');
	let desired_res = qos_enabled
		? qos.build_host_desired(uci_hosts)
		: { desired: {}, ordered: [], warnings: [], vmeters_used: 0 };
	let desired_map = desired_res.desired;
	let hw_by_mac = {};
	for (let it in (hostpol.items || []))
		hw_by_mac[it.mac] = it;

	let missing_hw = [];
	let rate_mismatch = [];
	let extra_hw = [];
	for (let mac, want in desired_map) {
		let cur = hw_by_mac[mac];
		if (!cur) {
			push(missing_hw, mac);
		} else if (cur.ingress_kbps != want.ingress_kbps || cur.egress_kbps != want.egress_kbps) {
			push(rate_mismatch, `${mac} (uci ${want.ingress_kbps}/${want.egress_kbps} vs hw ${cur.ingress_kbps}/${cur.egress_kbps})`);
		}
	}
	for (let mac, cur in hw_by_mac) {
		if (!desired_map[mac])
			push(extra_hw, mac);
	}

	let is_dpi_hostpol = (hostpol.backend == 'airoha_dpi_host_limit');
	if (!hostpol.available) {
		add_check('hostpol_sync', 'warn', 'Host Policing table',
			'Host rate-limit table unavailable (/proc/airoha_dpi/host_limits or /proc/net/airoha_qos_hosts)',
			'Load kmod-airoha-dpi (or kmod-airoha-ifc-qos) or rely on nftables airoha_qos_host_limit chain.');
	} else if (length(missing_hw) > 0) {
		add_check('hostpol_sync', 'fail', 'Host Policing UCI/HW sync',
			`Configured MAC(s) missing in HW host table: ${join(', ', missing_hw)}`,
			`Run \`/usr/libexec/airoha-qos-apply hostpol-only\` and check host slot limits (max ${hostpol.entries_max} ${is_dpi_hostpol ? 'devices' : 'entries'}).`);
	} else if (length(rate_mismatch) > 0) {
		add_check('hostpol_sync', 'warn', 'Host Policing UCI/HW sync',
			`Rate mismatch: ${join('; ', rate_mismatch)}`,
			'Re-apply QoS (`reload`) to synchronize UCI rates into hardware.');
	} else if (length(extra_hw) > 0 && length(uci_hosts) > 0) {
		add_check('hostpol_sync', 'warn', 'Host Policing UCI/HW sync',
			`Extra unconfigured HW entries: ${join(', ', extra_hw)}`,
			'Re-apply QoS or remove stale manual host entries.');
	} else if (hostpol.vmeters_used >= hostpol.vmeters_max || hostpol.entries_used >= hostpol.entries_max) {
		let cap_msg = is_dpi_hostpol
			? `Full: ${hostpol.entries_used}/${hostpol.entries_max} devices`
			: `Full: ${hostpol.entries_used}/${hostpol.entries_max} entries, ${hostpol.vmeters_used}/${hostpol.vmeters_max} vmeters`;
		add_check('hostpol_sync', 'warn', 'Host Policing table capacity',
			cap_msg,
			`Additional host limits cannot be programmed once ${hostpol.entries_max} ${is_dpi_hostpol ? 'devices' : 'entries'} are exhausted.`);
	} else {
		let ok_msg = is_dpi_hostpol
			? `${hostpol.entries_used}/${hostpol.entries_max} devices synchronized`
			: `${hostpol.entries_used}/${hostpol.entries_max} entries, ${hostpol.vmeters_used}/${hostpol.vmeters_max} meters synchronized`;
		add_check('hostpol_sync', 'pass', 'Host Policing UCI/HW sync', ok_msg);
	}

	/* Build per-host inspection records (all HW hostpol entries + optional target MAC) */
	let inspect_macs = [];
	let seen_mac = {};
	for (let it in (hostpol.items || [])) {
		if (target.mac && it.mac != target.mac)
			continue;
		seen_mac[it.mac] = true;
		push(inspect_macs, it.mac);
	}
	if (target.mac && !seen_mac[target.mac])
		push(inspect_macs, target.mac);

	let host_reports = [];
	let unbound_issues = [];
	let overshoot_issues = [];
	let sw_bypass_issues = [];
	let router_mac_fallback_count = 0;

	for (let mac in inspect_macs) {
		let hw_it = hw_by_mac[mac] || null;
		let uci_it = desired_map[mac] || null;
		let ips = neigh.mac_to_ips[mac] || [];
		if (target.mac == mac && target.ip && index(ips, target.ip) < 0)
			push(ips, target.ip);

		let ul_bound = 0, dl_bound = 0, ul_unbound = 0, dl_unbound = 0;
		let ul_deepq_bad = 0, dl_deepq_bad = 0;
		let in_devs = {}, out_devs = {};

		for (let f in fe_flows.flows) {
			if (f.deleting)
				continue;
			let match_ul_pol = (hw_it && hw_it.ingress_kbps > 0 && f.pol_host && f.pol == hw_it.ingress_pol1);
			let match_dl_pol = (hw_it && hw_it.egress_kbps > 0 && f.pol_host && f.pol == hw_it.egress_pol1);
			let match_ul_mac = (f.hsrc != null && f.hsrc != ZERO_MAC && f.hsrc == mac);
			let match_dl_mac = (f.dst != null && f.dst != ZERO_MAC && f.dst == mac);

			if (match_ul_pol || match_ul_mac) {
				if (f.in_dev != '') in_devs[f.in_dev] = (in_devs[f.in_dev] || 0) + 1;
				if (match_ul_pol) {
					ul_bound++;
					if (!f.deepq) ul_deepq_bad++;
				} else if (hw_it && hw_it.ingress_kbps > 0 && f.pol < 0) {
					ul_unbound++;
				}
			}
			if (match_dl_pol || match_dl_mac) {
				if (f.out_dev != '') out_devs[f.out_dev] = (out_devs[f.out_dev] || 0) + 1;
				if (match_dl_pol) {
					dl_bound++;
					if (!f.deepq) dl_deepq_bad++;
				} else if (hw_it && hw_it.egress_kbps > 0 && f.pol < 0) {
					dl_unbound++;
				}
			}
		}

		let ct = ct_offload.by_mac[mac] || null;
		if (!ct && length(ips) > 0) {
			for (let ip in ips) {
				if (ct_offload.by_ip[ip]) {
					ct = ct_offload.by_ip[ip];
					break;
				}
			}
		}
		let d = (deltas && deltas.hosts_by_mac) ? (deltas.hosts_by_mac[mac] || null) : null;

		let hrep = {
			mac,
			ips,
			in_hw: hw_it != null,
			in_uci: uci_it != null,
			idx: hw_it ? hw_it.idx : -1,
			ingress_kbps: hw_it ? hw_it.ingress_kbps : (uci_it ? uci_it.ingress_kbps : 0),
			egress_kbps: hw_it ? hw_it.egress_kbps : (uci_it ? uci_it.egress_kbps : 0),
			ingress_pol1: hw_it ? hw_it.ingress_pol1 : -1,
			egress_pol1: hw_it ? hw_it.egress_pol1 : -1,
			rx_bytes: hw_it ? hw_it.rx_bytes : 0,
			tx_bytes: hw_it ? hw_it.tx_bytes : 0,
			live_ul_kbps: d ? d.ul_kbps : null,
			live_dl_kbps: d ? d.dl_kbps : null,
			ul_bound,
			dl_bound,
			ul_unbound,
			dl_unbound,
			ul_deepq_bad,
			dl_deepq_bad,
			in_devs,
			out_devs,
			conntrack: ct
		};
		push(host_reports, hrep);

		if (ul_unbound > 0)
			push(unbound_issues, `${mac} UL (${ul_unbound} unbound flow(s) despite ingress=${hrep.ingress_kbps}kbps)`);
		if (dl_unbound > 0)
			push(unbound_issues, `${mac} DL (${dl_unbound} unbound flow(s) despite egress=${hrep.egress_kbps}kbps)`);

		if (d != null && hw_it != null) {
			if (hw_it.ingress_kbps > 0 && d.ul_kbps > (hw_it.ingress_kbps * 1.25 + 500))
				push(overshoot_issues, `${mac} UL ${fmt_mbps(d.ul_kbps)} Mbps > cap ${fmt_mbps(hw_it.ingress_kbps)} Mbps`);
			if (hw_it.egress_kbps > 0 && d.dl_kbps > (hw_it.egress_kbps * 1.25 + 500))
				push(overshoot_issues, `${mac} DL ${fmt_mbps(d.dl_kbps)} Mbps > cap ${fmt_mbps(hw_it.egress_kbps)} Mbps`);
		}

		if (ct != null && ct.sw_only >= 2 && ct.sw_only_bytes > 65536 &&
		    (ct.offloaded == 0 || ct.sw_only_bytes > ct.offloaded_bytes)) {
			let pct = ct.total > 0 ? int((ct.offloaded * 100) / ct.total) : 0;
			let extra = ct.fakeip_sw > 0 ? `, fake-ip=${ct.fakeip_sw}` : '';
			push(sw_bypass_issues, `${mac} (${ct.offloaded}/${ct.total} [${pct}%] HW offloaded, sw=${fmt_bytes(ct.sw_only_bytes)}${extra})`);
		}
	}

	/* Detect Wi-Fi / routed upload flows whose hsrc fell back to a router MAC */
	if (fe_flows.has_mac_fields && length(keys(router_mac_set)) > 0 && hostpol.entries_used > 0) {
		for (let f in fe_flows.flows) {
			if (f.deleting || f.kind == 'bridge')
				continue;
			if (is_wifi_dev(f.in_dev) && f.hsrc && router_mac_set[f.hsrc] && f.pol < 0)
				router_mac_fallback_count++;
		}
	}

	/* 5. Host flow binding check */
	if (length(unbound_issues) > 0) {
		add_check('hostpol_flow_bind', 'fail', 'Host Policing flow binding',
			join('; ', unbound_issues),
			'Active hardware flows for a rate-limited MAC have pol=-1. Re-apply hostpol or flush conntrack.');
	} else if (router_mac_fallback_count > 0) {
		add_check('hostpol_flow_bind', 'warn', 'Host Policing Wi-Fi source MAC',
			`${router_mac_fallback_count} Wi-Fi ingress flow(s) have hsrc=router MAC (pol=-1)`,
			'Client ARP/NDP neighbor entry may be missing on br-lan when flow was offloaded.');
	} else if (hostpol.entries_used > 0 || target.mac != null) {
		let mac_note = fe_flows.has_mac_fields ? 'hsrc/dst MAC check active' : 'legacy kernel (no hsrc/dst in flows)';
		add_check('hostpol_flow_bind', 'pass', 'Host Policing flow binding',
			`No unbound policed flows detected (${mac_note})`);
	}

	/* 6. Software/Proxy offload bypass check */
	if (length(sw_bypass_issues) > 0) {
		let hint = 'CPU-routed flows bypass hardware offload policing (e.g. TUN/TPROXY/proxy/VPN or DPI-gate <4 pkts).';
		if (length(nft_forward.proxy_hints) > 0)
			hint += ` Proxy hints in fw4: ${join(', ', nft_forward.proxy_hints)}.`;
		add_check('offload_bypass', 'warn', 'Hardware offload bypass (CPU slow path)',
			join('; ', sw_bypass_issues), hint);
	} else if (ct_offload.available && ct_offload.total > 0) {
		let gpct = int((ct_offload.offloaded * 100) / ct_offload.total);
		let level = (ct_offload.offloaded == 0 && ct_offload.sw_only >= 5 && ct_offload.sw_only_bytes > 262144) ? 'warn' : 'pass';
		add_check('offload_bypass', level, 'Conntrack HW offload ratio',
			`${ct_offload.offloaded}/${ct_offload.total} (${gpct}%) forwarded flows offloaded (HW ${fmt_bytes(ct_offload.offloaded_bytes)}, SW ${fmt_bytes(ct_offload.sw_only_bytes)})`,
			level == 'warn' ? 'No forwarded flows are offloaded; check firewall offload / proxy interception.' : '');
	}

	/* 7. Live rate enforcement check (2-sample mode) */
	if (deltas != null) {
		if (length(overshoot_issues) > 0) {
			add_check('rate_enforce', 'fail', 'Live rate enforcement',
				`Overshoot: ${join('; ', overshoot_issues)}`,
				'Check host-limit binding, hardware offload path, and whether burst/multiple devices share path.');
		} else if (hostpol.entries_used > 0) {
			let drop_note = deltas.te_pm ? `te_pm pol_drop +${deltas.te_pm.pol_drop}, tail_drop +${deltas.te_pm.tail_drop}` : 'no te_pm';
			add_check('rate_enforce', 'pass', 'Live rate enforcement',
				`All policed hosts within cap over ${sprintf('%.1fs', deltas.elapsed_sec)} (${drop_note})`);
		}
	}

	/* 8. DPI meter App-Limit / Audit checks */
	let audit_limited = [];
	let pol2_overshoot = [];
	for (let g in (audit_mib.groups || [])) {
		if (g.ul_kbps > 0 || g.dl_kbps > 0) {
			let gd = (deltas && deltas.audit_by_grp) ? (deltas.audit_by_grp['' + g.grp] || null) : null;
			let rec = {
				grp: g.grp,
				label: g.label || `grp_${g.grp}`,
				ul_kbps: g.ul_kbps,
				dl_kbps: g.dl_kbps,
				ul_drop: g.ul_drop,
				dl_drop: g.dl_drop,
				live_ul_kbps: gd ? gd.ul_kbps : null,
				live_dl_kbps: gd ? gd.dl_kbps : null,
				ul_drop_delta: gd ? gd.ul_drop : null,
				dl_drop_delta: gd ? gd.dl_drop : null
			};
			push(audit_limited, rec);
			if (gd != null) {
				if (g.ul_kbps > 0 && gd.ul_kbps > (g.ul_kbps * 1.25 + 500))
					push(pol2_overshoot, `${rec.label} UL ${fmt_mbps(gd.ul_kbps)} > ${fmt_mbps(g.ul_kbps)} Mbps`);
				if (g.dl_kbps > 0 && gd.dl_kbps > (g.dl_kbps * 1.25 + 500))
					push(pol2_overshoot, `${rec.label} DL ${fmt_mbps(gd.dl_kbps)} > ${fmt_mbps(g.dl_kbps)} Mbps`);
			}
		}
	}

	let uci_app_limit_en = 0;
	for (let al in uci_app_limits) {
		if (qos.is_truthy(al.enabled ?? '1') && (al.action || 'limit') != 'block')
			uci_app_limit_en++;
	}
	if (uci_app_limit_en > 0 && (!audit_mib.available || !audit_mib.enabled)) {
		add_check('pol2_audit', 'fail', 'App-Limit meter engine',
			`${uci_app_limit_en} app-limit rule(s) configured but DPI group meter is disabled`,
			'Ensure kmod-airoha-dpi is loaded and audit_enabled=1.');
	} else if (length(pol2_overshoot) > 0) {
		add_check('pol2_audit', 'fail', 'App-Limit enforcement',
			`Overshoot: ${join('; ', pol2_overshoot)}`,
			'Check deepq=1 and whether DPI classified flows before offload.');
	} else if (length(audit_limited) > 0) {
		add_check('pol2_audit', 'pass', 'App-Limit meter engine',
			`${length(audit_limited)} active rate-limited group(s), audit_enabled=${audit_mib.enabled ? 1 : 0}`);
	}

	/* 9. Port shaper & tc qdisc sanity */
	let port_reports = [];
	let noop_ports = [];
	let shaper_mismatch = [];
	let uci_port_by_dev = {};
	for (let p in uci_ports) {
		if (p.device)
			uci_port_by_dev[p.device] = p;
	}
	let all_devs = {};
	for (let sp in shaper.ports)
		all_devs[sp.dev] = true;
	for (let dev, _ in tc_qdiscs)
		all_devs[dev] = true;
	for (let dev, _ in uci_port_by_dev)
		all_devs[dev] = true;

	let sorted_devs = sort(keys(all_devs));
	for (let dev in sorted_devs) {
		let sp = shaper.by_dev[dev] || null;
		let tc = tc_qdiscs[dev] || null;
		let up = uci_port_by_dev[dev] || null;
		let uci_shaper_kbps = (up && qos.is_truthy(up.enabled ?? '1')) ? (qos.parse_uint(up.shaper_kbps ?? '0', 0, 10000000) || 0) : 0;

		let root_kind = tc ? (tc.root_kind || tc.mode || 'none') : 'unknown';
		if (root_kind == 'noop')
			push(noop_ports, dev);

		if (uci_shaper_kbps > 0) {
			let hw_rate = sp ? (sp.l3te_dq_kbps > 0 ? sp.l3te_dq_kbps : sp.l2te_kbps) : 0;
			let tc_rate = (tc && tc.rate_kbps) ? tc.rate_kbps : 0;
			let eff = hw_rate > 0 ? hw_rate : tc_rate;
			if (eff == 0 || (eff < uci_shaper_kbps * 0.85 || eff > uci_shaper_kbps * 1.15))
				push(shaper_mismatch, `${dev} (uci=${uci_shaper_kbps}kbps hw=${hw_rate}kbps tc=${tc_rate}kbps)`);
		}

		push(port_reports, {
			dev,
			root_qdisc: root_kind,
			tc_tbf_kbps: (tc && tc.rate_kbps) ? tc.rate_kbps : 0,
			uci_shaper_kbps,
			l2te_st: sp ? sp.l2te_st : 0,
			l2te_kbps: sp ? sp.l2te_kbps : 0,
			l3te_dq_st: sp ? sp.l3te_dq_st : 0,
			l3te_dq_kbps: sp ? sp.l3te_dq_kbps : 0
		});
	}

	if (length(noop_ports) > 0) {
		add_check('port_qdisc', 'fail', 'Port qdisc sanity',
			`Blackhole 'noop' qdisc detected on: ${join(', ', noop_ports)}`,
			'Run `tc qdisc del dev <dev> root` or reload airoha-qos.');
	} else if (length(shaper_mismatch) > 0) {
		add_check('port_qdisc', 'warn', 'Port shaper UCI/HW sync',
			`Mismatch: ${join('; ', shaper_mismatch)}`,
			'Re-apply QoS port configuration.');
	} else if (length(port_reports) > 0) {
		let shaper_cnt = (airoha_qos_stats && airoha_qos_stats.available) ? +(airoha_qos_stats.shaper_count || 0) : 0;
		add_check('port_qdisc', 'pass', 'Port shaper & qdisc',
			`${length(port_reports)} port(s) checked, qdma_shapers=${shaper_cnt}`);
	}

	let overall = 'ok';
	for (let c in checks) {
		if (c.level == 'fail') {
			overall = 'fail';
			break;
		}
		if (c.level == 'warn')
			overall = 'warn';
	}

	return {
		status: overall,
		target: (target.mac || target.ip) ? target : null,
		checks,
		fe_state,
		flows_summary: {
			available: fe_flows.available,
			total: fe_flows.total,
			active: fe_flows.active,
			deleting: fe_flows.deleting,
			deepq_count: fe_flows.deepq_count,
			pol1_bound: fe_flows.pol1_bound,
			pol1_host_bound: fe_flows.pol1_host_bound,
			pol2_bound: fe_flows.pol2_bound,
			has_mac_fields: fe_flows.has_mac_fields,
			deepq_violations: length(fe_flows.deepq_violations),
			by_pair: fe_flows.by_pair
		},
		te_pm: te_flow.te_pm || null,
		te_pm_delta: deltas ? deltas.te_pm : null,
		elapsed_sec: deltas ? deltas.elapsed_sec : 0,
		ppe_overview,
		airoha_qos_stats,
		srcmac,
		dpi_status,
		nft_forward,
		conntrack_global: {
			available: ct_offload.available,
			total: ct_offload.total,
			offloaded: ct_offload.offloaded,
			sw_only: ct_offload.sw_only,
			offloaded_bytes: ct_offload.offloaded_bytes,
			sw_only_bytes: ct_offload.sw_only_bytes,
			fakeip_sw: ct_offload.fakeip_sw
		},
		hosts: host_reports,
		audit_limited,
		ports: port_reports
	};
};

/**
 * Render an analyze_qos_probe() result into a concise CLI diagnostic report.
 */
export function format_probe_report(rep, opts) {
	let lines = [];
	let badge = (lvl) => (lvl == 'fail' ? '[FAIL]' : (lvl == 'warn' ? '[WARN]' : '[PASS]'));
	let hdr = `=== Airoha AN7581 QoS Probe [${uc(rep.status)}] ===`;
	if (rep.elapsed_sec > 0)
		hdr += sprintf(' (window %.1fs)', rep.elapsed_sec);
	push(lines, hdr);

	if (rep.target) {
		push(lines, `Target: mac=${rep.target.mac || '-'} ip=${rep.target.ip || (length(rep.target.ips) ? join(',', rep.target.ips) : '-')}`);
	}

	/* Diagnostic checks */
	push(lines, '');
	push(lines, '-- Diagnostics --');
	for (let c in rep.checks) {
		push(lines, `  ${badge(c.level)} ${pad_r(c.title, 30)} ${c.detail}`);
		if (c.hint != '')
			push(lines, `         -> ${c.hint}`);
	}

	/* Pipeline summary */
	push(lines, '');
	push(lines, '-- Hardware Pipeline --');
	if (rep.ppe_overview && (rep.ppe_overview.ppe1_present || rep.ppe_overview.ppe2_present)) {
		let sram_fb = rep.ppe_overview.ppe2_present ? 16384 : 8192;
		let sram_v = (rep.ppe_overview.sram_entries != null && +rep.ppe_overview.sram_entries > 0) ? +rep.ppe_overview.sram_entries : sram_fb;
		let dram_v = (rep.ppe_overview.dram_entries != null && +rep.ppe_overview.dram_entries >= 0) ? +rep.ppe_overview.dram_entries : 16384;
		push(lines, `  PPE2: ppe1=${rep.ppe_overview.ppe1_present ? 1 : 0} ppe2=${rep.ppe_overview.ppe2_present ? 1 : 0} entries=${rep.ppe_overview.entries || 0} (SRAM ${sram_v} / DRAM ${dram_v})`);
	}
	if (rep.airoha_qos_stats && rep.airoha_qos_stats.available) {
		let aq = rep.airoha_qos_stats;
		push(lines, `  IFC QoS: vip=${aq.vip_slots} fe_vip=${aq.fe_vip_slots} user=${aq.user_slots} hosts=${aq.hosts_used}/${aq.host_slots} dpi_rules=${aq.dpi_rules_used} shapers=${aq.shaper_count}`);
	}
	if (rep.srcmac && rep.srcmac.available && length(rep.srcmac.entries) > 0) {
		push(lines, `  PPE SrcMAC rules: ${length(rep.srcmac.entries)}`);
	}
	let fs = rep.flows_summary;
	if (rep.fe_state.available || fs.available) {
		let pairs = join(', ', map(sort(keys(fs.by_pair || {})), (k) => `${k}:${fs.by_pair[k]}`));
		push(lines, `  FE: enabled=${rep.fe_state.enabled ? 1 : 0} bindings=${rep.fe_state.bindings} flows=${fs.active} deepq=${fs.deepq_count}/${fs.active} pol1=${fs.pol1_bound}(host=${fs.pol1_host_bound}) pol2=${fs.pol2_bound} violations=${fs.deepq_violations}`);
		if (pairs != '')
			push(lines, `  Paths: ${pairs}`);
	}
	if (rep.te_pm) {
		let pm = rep.te_pm;
		let pm_line = `  TE PM: pkts=${pm.pkts} pol_drop=${pm.pol_drop} tail_drop=${pm.tail_drop} wred_drop=${pm.wred_y_drop + pm.wred_g_drop} ce=${pm.ce_mark}`;
		if (rep.te_pm_delta) {
			let d = rep.te_pm_delta;
			pm_line += ` | delta: +${d.pkts} (${d.pps} pps) pol_drop=+${d.pol_drop} tail=+${d.tail_drop} wred=+${d.wred_y_drop + d.wred_g_drop}`;
		}
		push(lines, pm_line);
	}
	if (rep.conntrack_global.available) {
		let cg = rep.conntrack_global;
		let pct = cg.total > 0 ? int((cg.offloaded * 100) / cg.total) : 0;
		push(lines, `  Conntrack: ${cg.offloaded}/${cg.total} (${pct}%) HW offloaded | HW=${fmt_bytes(cg.offloaded_bytes)} SW=${fmt_bytes(cg.sw_only_bytes)}${cg.fakeip_sw > 0 ? ` fake-ip-sw=${cg.fakeip_sw}` : ''}`);
	}

	/* Per-device Host Policing table */
	if (length(rep.hosts) > 0) {
		push(lines, '');
		push(lines, '-- Per-Device Host Limiting --');
		push(lines, '  MAC                IP(s)            Cap UL/DL(Mbps)  Live UL/DL(Mbps)  Flows(B/U)  Offload');
		for (let h in rep.hosts) {
			let ip_str = length(h.ips) > 0 ? h.ips[0] : '-';
			let cap_str = `${h.ingress_kbps > 0 ? fmt_mbps(h.ingress_kbps) : '-'}/${h.egress_kbps > 0 ? fmt_mbps(h.egress_kbps) : '-'}`;
			let live_str = (h.live_ul_kbps != null)
				? `${fmt_mbps(h.live_ul_kbps)}/${fmt_mbps(h.live_dl_kbps)}`
				: '-/-';
			let fl_str = `${h.ul_bound}+${h.dl_bound}/${h.ul_unbound}+${h.dl_unbound}`;
			let ct_str = '-';
			if (h.conntrack && h.conntrack.total > 0)
				ct_str = `${h.conntrack.offloaded}/${h.conntrack.total}`;
			push(lines, `  ${pad_r(h.mac, 18)} ${pad_r(ip_str, 16)} ${pad_r(cap_str, 16)} ${pad_r(live_str, 17)} ${pad_r(fl_str, 11)} ${ct_str}`);

			if (h.conntrack && length(h.conntrack.sample_sw) > 0 && h.conntrack.sw_only_bytes > 65536) {
				for (let sw in h.conntrack.sample_sw) {
					if (sw.bytes < 4096)
						continue;
					let tag = sw.is_fakeip ? ' [FAKE-IP/PROXY]' : '';
					push(lines, `    SW-only flow: ${sw.proto} ${sw.src}:${sw.sport} -> ${sw.dst}:${sw.dport} (${fmt_bytes(sw.bytes)}, ${sw.packets} pkts)${tag}`);
				}
			}
		}
	}

	/* DPI meter App-Limit groups */
	if (length(rep.audit_limited) > 0) {
		push(lines, '');
		push(lines, '-- App Limit Groups (DPI Meter) --');
		push(lines, '  Grp  Label                  Cap UL/DL(Mbps)  Live UL/DL(Mbps)  Drops(UL/DL)');
		for (let g in rep.audit_limited) {
			let cap = `${g.ul_kbps > 0 ? fmt_mbps(g.ul_kbps) : '-'}/${g.dl_kbps > 0 ? fmt_mbps(g.dl_kbps) : '-'}`;
			let live = (g.live_ul_kbps != null) ? `${fmt_mbps(g.live_ul_kbps)}/${fmt_mbps(g.live_dl_kbps)}` : '-/-';
			let dr = `${g.ul_drop}/${g.dl_drop}`;
			if (g.ul_drop_delta != null)
				dr += ` (+${g.ul_drop_delta}/+${g.dl_drop_delta})`;
			push(lines, `  ${pad_l(g.grp, 3)}  ${pad_r(g.label, 22)} ${pad_r(cap, 16)} ${pad_r(live, 17)} ${dr}`);
		}
	}

	/* Port shaper / qdisc summary */
	if (length(rep.ports) > 0) {
		push(lines, '');
		push(lines, '-- Ports & Shapers --');
		push(lines, '  Dev    Qdisc   UCI(kbps)   QDMA(kbps)  TC_TBF(kbps)');
		for (let p in rep.ports) {
			let hw_kbps = p.l3te_dq_kbps > 0 ? p.l3te_dq_kbps : p.l2te_kbps;
			push(lines, `  ${pad_r(p.dev, 6)} ${pad_r(p.root_qdisc, 7)} ${pad_l(p.uci_shaper_kbps, 9)}   ${pad_l(hw_kbps, 10)}  ${pad_l(p.tc_tbf_kbps, 12)}`);
		}
	}

	return join('\n', lines) + '\n';
};
