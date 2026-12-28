// SPDX-License-Identifier: GPL-2.0-only
'use strict';

import { glob, readfile, stat } from 'fs';
import { parse_audit_line } from 'airoha.audit_event';
import * as hw from 'airoha.qos_hw';

/* Re-export Airoha AN7581 primitives from airoha.qos_hw. */
export const HOSTPOL_MAX_ENTRIES = hw.HOSTPOL_MAX_ENTRIES;
export const HOSTPOL_MAX_VMETERS = hw.HOSTPOL_MAX_VMETERS;
export const HOSTPOL_RATE_MAX_KBPS = hw.HOSTPOL_RATE_MAX_KBPS;
export const HOST_BLOCK_MAX_ENTRIES = hw.HOST_BLOCK_MAX_ENTRIES;
export const TBF_MIN_BURST = hw.TBF_MIN_BURST;
export const TBF_MAX_BURST = hw.TBF_MAX_BURST;
export const TBF_DEFAULT_BURST = hw.TBF_DEFAULT_BURST;
export const VOQ_COUNT = hw.VOQ_COUNT;
export const COS_MAX = hw.COS_MAX;
export const QOS_POL_BURST_MAX = hw.QOS_POL_BURST_MAX;
export const FLOW_SLOTS_MAX = hw.FLOW_SLOTS_MAX;
export const GROUP_SLOTS_MAX = hw.GROUP_SLOTS_MAX;
export const DOS_TYPES = hw.DOS_TYPES;
export const DOS_DEFAULT_ICMP_TH = hw.DOS_DEFAULT_ICMP_TH;
export const DOS_DEFAULT_FIN_TH = hw.DOS_DEFAULT_FIN_TH;
export const DOS_DEFAULT_SYN_TH = hw.DOS_DEFAULT_SYN_TH;
export const DOS_DEFAULT_PORT_MASK = hw.DOS_DEFAULT_PORT_MASK;
export const UNSUPPORTED_ASIC_REASON = hw.UNSUPPORTED_ASIC_REASON;
export const DSCP_MAP = hw.DSCP_MAP;
export const DEFAULT_APP_CATEGORIES = hw.DEFAULT_APP_CATEGORIES;

export const NFT_INCLUDE_PATH = '/etc/nftables.d/90-airoha-qos.nft';
export const APP_CATALOG_PATH = '/usr/share/airoha-qos/app_signatures.json';
export const APP_CATALOG_CUSTOM_PATH = '/etc/airoha-qos/app_signatures.json';
export const APP_CATALOG_MAX_APPS = hw.APP_CATALOG_MAX_APPS;
export const DPI_MAX_DOM_RULES = 24576;
export const DPI_MAX_SIG_RULES = 2048;
export const DPI_MAX_APPS      = 16384;
export const DPI_LEGACY_DOM_RULES = 4000;
export const DPI_LEGACY_SIG_RULES = 500;
export const OAF_DEFAULT_PATH = '/usr/share/airoha-qos/custom_oaf.cfg';
export const OAF_CUSTOM_PATH = '/etc/airoha-qos/custom_oaf.cfg';
export const AUTORATE_STATE_PATH = '/var/run/airoha-qos/autorate.json';

/* Conntrack mark upper-byte bit definitions matching kmod/airoha_dpi.h */
export const DPI_MARK_MASK      = 0xff000000;
export const DPI_MARK_DONE      = 0x80000000;
export const DPI_MARK_BT        = 0x40000000;
export const DPI_MARK_EXEMPT    = 0x20000000;
export const DPI_MARK_MANUAL    = 0x10000000;
export const DPI_MARK_COS_VALID = 0x08000000;
export const DPI_MARK_COS_SHIFT = 24;
export const DPI_MARK_COS_MASK  = 0x07000000;

export const QUEUE_ROLES = [
	{ cos: 7, tag: 'Q7', name: 'Control / DNS / ICMP', desc: 'DNS, SSH, ICMP, critical control plane' },
	{ cos: 6, tag: 'Q6', name: 'Games / Voice / ACK', desc: 'Console/PC/mobile gaming, VoIP, pure TCP ACK' },
	{ cos: 5, tag: 'Q5', name: 'Interactive / Remote', desc: 'Meetings, remote desktop, IM, finance' },
	{ cos: 4, tag: 'Q4', name: 'Video / Web Fast', desc: 'Streaming video, live media, Web lane A' },
	{ cos: 3, tag: 'Q3', name: 'Web Balanced', desc: 'General HTTPS/QUIC, Web lane B' },
	{ cos: 2, tag: 'Q2', name: 'Default / Normal', desc: 'Default unclassified flows, Web lane C' },
	{ cos: 1, tag: 'Q1', name: 'Elephant / CDN Bulk', desc: 'Auto-demoted large transfers & game patches' },
	{ cos: 0, tag: 'Q0', name: 'BT / P2P / Scavenger', desc: 'BitTorrent, DHT, uTP, Xunlei, background bulk' }
];

/*
 * 8-VoQ Hardware Weight Presets (applied via QDMA WRR / tc ets).
 * Higher VoQ = higher priority (VoQ 7 = highest, VoQ 0 = lowest).
 */
export const QUEUE_PRESETS = {
	smart_default: {
		id: 'smart_default',
		name: 'Smart Default',
		strict_bands: 2,
		quanta: { '5': 10000, '4': 6000, '3': 4000, '2': 3000, '1': 1200, '0': 500 }
	},
	esports: {
		id: 'esports',
		name: 'Esports Ultra-Low Latency',
		strict_bands: 3,
		quanta: { '4': 6000, '3': 4000, '2': 2500, '1': 800, '0': 300 }
	},
	media_priority: {
		id: 'media_priority',
		name: 'Media Priority',
		strict_bands: 1,
		quanta: { '6': 8000, '5': 7000, '4': 6500, '3': 4500, '2': 2500, '1': 1000, '0': 400 }
	},
	fair_all: {
		id: 'fair_all',
		name: 'Fair All-Queue',
		strict_bands: 0,
		quanta: { '7': 6000, '6': 5000, '5': 4500, '4': 4000, '3': 3500, '2': 2500, '1': 1500, '0': 800 }
	}
};

export const te_dir = hw.te_dir;
export const te_file = hw.te_file;
export const sys_net_dir = hw.sys_net_dir;
export const is_truthy = hw.is_truthy;
export const parse_uint = hw.parse_uint;
export const normalize_mac = hw.normalize_mac;
export const valid_netdev_name = hw.valid_netdev_name;
export const discover_ni_ports = hw.discover_ni_ports;
export const normalize_ip = hw.normalize_ip;
export const format_port_expr = hw.format_port_expr;
export const parse_dscp = hw.parse_dscp;
export const parse_hostpol = hw.parse_hostpol;
export const parse_te_flow = hw.parse_te_flow;
export const parse_dos = hw.parse_dos;
export const parse_schedule_time = hw.parse_schedule_time;
export const parse_schedule_days = hw.parse_schedule_days;
export const normalize_schedule = hw.normalize_schedule;
export const validate_schedule_input = hw.validate_schedule_input;
export const is_schedule_active = hw.is_schedule_active;
export const has_any_scheduled_rules = hw.has_any_scheduled_rules;
export const compute_schedule_fingerprint = hw.compute_schedule_fingerprint;
export const normalize_host_rule = hw.normalize_host_rule;
export const build_host_desired = hw.build_host_desired;
export const build_host_block_plan = hw.build_host_block_plan;
export const parse_host_block_counters = hw.parse_host_block_counters;
export const diff_hostpol_commands = hw.diff_hostpol_commands;
export const normalize_domain = hw.normalize_domain;
export const normalize_port_list = hw.normalize_port_list;
export const load_app_catalog = hw.load_app_catalog;
export const app_catalog_custom_path = hw.app_catalog_custom_path;
export const upsert_catalog_app = hw.upsert_catalog_app;
export const delete_catalog_app = hw.delete_catalog_app;
export const parse_batch_import = hw.parse_batch_import;
export const parse_tc_rate_kbps = hw.parse_tc_rate_kbps;
export const parse_tc_size_bytes = hw.parse_tc_size_bytes;
export const parse_tc_qdisc = hw.parse_tc_qdisc;
export const build_port_tc_plan = hw.build_port_tc_plan;
export const check_port_preflight = hw.check_port_preflight;
export const build_port_rollback_cmds = hw.build_port_rollback_cmds;
export const match_port_tc_live = hw.match_port_tc_live;
export const parse_mirror = hw.parse_mirror;
export const build_dos_plan = hw.build_dos_plan;
export const diff_policer_commands = hw.diff_policer_commands;
export const build_wred_commands = hw.build_wred_commands;
export const wred_matches_live = hw.wred_matches_live;
export const build_mirror_commands = hw.build_mirror_commands;
export const parse_tunnel = hw.parse_tunnel;
export const parse_crypto_debug = hw.parse_crypto_debug;
export const parse_pie = hw.parse_pie;
export const parse_cls = hw.parse_cls;
export const parse_storm = hw.parse_storm;
export const parse_specpkt = hw.parse_specpkt;
export const parse_l2_cls = hw.parse_l2_cls;
export const parse_pfc = hw.parse_pfc;
export const unsupported_hw_block = hw.unsupported_hw_block;
export const parse_airoha_qos_stats = hw.parse_airoha_qos_stats;
export const parse_airoha_qos_hosts = hw.parse_airoha_qos_hosts;
export const parse_airoha_ppe_srcmac = hw.parse_airoha_ppe_srcmac;
export const parse_airoha_eip93 = hw.parse_airoha_eip93;
export const build_host_limit_nft_chain = hw.build_host_limit_nft_chain;
export const build_dos_nft_chain = hw.build_dos_nft_chain;
export const parse_dpi_group_stats = hw.parse_dpi_group_stats;
export const parse_dpi_host_limits = hw.parse_dpi_host_limits;
export const parse_dpi_hw_hosts = hw.parse_dpi_hw_hosts;
export const normalize_mirror_config = hw.normalize_mirror_config;
export const parse_tc_mirror_filters = hw.parse_tc_mirror_filters;
export const parse_mt7530_mirror = hw.parse_mt7530_mirror;
export const parse_dos_nft_status = hw.parse_dos_nft_status;

export function dpi_proc_dir() {
	return getenv('AIROHA_DPI_PROC') || '/proc/airoha_dpi';
};

export function dpi_proc_file(name) {
	return dpi_proc_dir() + '/' + name;
};

export function oaf_custom_path() {
	return getenv('AIROHA_OAF_CUSTOM') || OAF_CUSTOM_PATH;
};

export function oaf_default_path() {
	return getenv('AIROHA_OAF_DEFAULT') || OAF_DEFAULT_PATH;
};

export function load_oaf_text() {
	let custom_p = oaf_custom_path();
	let st = stat(custom_p);
	if (st != null && st.size > 0) {
		let txt = readfile(custom_p);
		if (txt != null)
			return { text: txt, custom: true, path: custom_p };
	}
	let def_p = oaf_default_path();
	let txt = readfile(def_p) || '';
	return { text: txt, custom: false, path: def_p };
};

const sanitize_comment = hw.sanitize_comment;

function sanitize_token(text, max_len) {
	let raw = trim('' + (text ?? ''));
	let clean = replace(raw, /[^a-zA-Z0-9._-]/g, '_');
	if (clean == '')
		clean = 'app';
	return substr(clean, 0, max_len || 31);
}

function sanitize_app_name(text, max_bytes) {
	let lim = max_bytes || 44;
	let raw = trim('' + (text ?? ''));
	let clean = replace(raw, /[[:cntrl:][:space:]]+/g, '_');
	clean = replace(clean, /^_+|_+$/g, '');
	if (clean == '')
		return 'app';
	if (length(clean) <= lim)
		return clean;
	/* Truncate at a valid UTF-8 codepoint boundary */
	let cut = lim;
	while (cut > 0 && (ord(clean, cut) & 0xc0) == 0x80)
		cut--;
	let out = substr(clean, 0, cut);
	return out != '' ? out : 'app';
}

function is_valid_ipv6_bare(s) {
	if (!s || index(s, ':') < 0 || index(s, ':::') >= 0 || index(s, '/') >= 0)
		return false;
	let colons = split(s, '::');
	if (length(colons) > 2)
		return false;
	let groups = 0;
	for (let half in colons) {
		if (half == '')
			continue;
		let parts = split(half, ':');
		for (let g in parts) {
			if (!match(g, /^[0-9a-fA-F]{1,4}$/))
				return false;
		}
		groups += length(parts);
	}
	if (length(colons) == 1 && groups != 8)
		return false;
	if (length(colons) == 2 && groups > 7)
		return false;
	return true;
}

/**
 * Enhanced IP/CIDR/IPv6-suffix-mask normalizer.
 * Supports:
 *   - IPv4 & IPv4/CIDR (e.g. 192.168.2.50, 192.168.2.0/24)
 *   - IPv6 & IPv6/CIDR (e.g. 2408:8207::/48)
 *   - IPv6 dynamic prefix suffix mask: "::1234/::ffff:ffff:ffff:ffff"
 * Returns { family: 'ip'|'ip6', value: str, mask?: str } or null.
 */
export function normalize_ip_ext(v) {
	if (v == null)
		return null;
	let s = trim('' + v);
	if (s == '')
		return null;

	let slash = index(s, '/');
	if (slash > 0) {
		let left = trim(substr(s, 0, slash));
		let right = trim(substr(s, slash + 1));
		if (index(right, ':') >= 0) {
			if (is_valid_ipv6_bare(left) && is_valid_ipv6_bare(right))
				return { family: 'ip6', value: lc(left), mask: lc(right) };
			return null;
		}
	}

	let std = hw.normalize_ip(s);
	if (std != null)
		return std;
	return null;
};

/**
 * Enhanced port matcher supporting negation ("!=80,443" or "!80,443").
 * Returns { expr: str, negate: bool } or null.
 */
export function format_port_expr_ext(v) {
	if (v == null)
		return null;
	let raw = trim('' + v);
	if (raw == '')
		return null;
	let negate = false;
	if (substr(raw, 0, 2) == '!=') {
		negate = true;
		raw = trim(substr(raw, 2));
	} else if (substr(raw, 0, 1) == '!') {
		negate = true;
		raw = trim(substr(raw, 1));
	}
	let expr = hw.format_port_expr(raw);
	if (expr == null)
		return null;
	return { expr, negate };
};

function render_ip_match(fam, dir_kw, ip_obj) {
	if (ip_obj == null)
		return null;
	if (ip_obj.mask != null)
		return `${fam} ${dir_kw} & ${ip_obj.mask} == ${ip_obj.value}`;
	return `${fam} ${dir_kw} ${ip_obj.value}`;
}

function render_port_match(l4, dir_kw, p_obj) {
	if (p_obj == null)
		return null;
	return p_obj.negate ? `${l4} ${dir_kw} != ${p_obj.expr}` : `${l4} ${dir_kw} ${p_obj.expr}`;
}

function str_to_hex(s) {
	let out = '';
	for (let i = 0; i < length(s); i++)
		out += sprintf('%02x', ord(s, i));
	return out;
}

/**
 * Parse OpenAppFilter (feature.cfg) syntax into structured kernel DPI rules.
 * Supports both:
 *   1. Native Airoha AN7581 syntax:
 *        # class <name> [@Q<0..7>]
 *        <id>:<name>:[<proto>:<port_range>:<uri_lit>:<host>:<bytes>],[...] [@Q<0..7>]
 *   2. Standard OpenAppFilter.0 / v3.0 / v4.0 syntax:
 *        #class <key> <class_id> <display_name> [@Q<0..7>]
 *        <id>~<name>:[<proto>;<sport>;<dport>;<host>;<req>;<dict>;<search>;<ignore>,...]
 *        <id> <name>:[<proto>;<sport>;<dport>;<host>;<req>;<dict>,...]
 */
export function parse_oaf_config(text, default_cos) {
	let doms = [];
	let sigs = [];
	let apps = [];
	let warnings = [];
	let cur_cos = parse_uint(default_cos ?? '5', 0, COS_MAX) ?? 5;
	let cur_class = 'custom';
	let app_seen = {};

	if (text == null || trim('' + text) == '')
		return { doms, sigs, apps, warnings };

	let lines = split('' + text, /\r?\n/);
	for (let ln = 0; ln < length(lines); ln++) {
		let raw = trim(lines[ln]);
		if (raw == '')
			continue;

		if (substr(raw, 0, 1) == '#') {
			let cm = match(raw, /^#\s*class\s+(.+)$/i);
			if (cm != null) {
				let cname = trim(cm[1]);
				let qm = match(cname, /@Q([0-7])\b/i);
				if (qm != null) {
					cur_cos = +qm[1];
					cname = trim(replace(cname, /@Q[0-7]\b/i, ''));
				} else {
					let low = lc(cname);
					if (match(low, /game|voice|meet|call|游戏|语音|会议/)) {
						cur_cos = 6;
					} else if (match(low, /control|dns|ssh|控制/)) {
						cur_cos = 7;
					} else if (match(low, /video|stream|live|media|music|视频|直播|音乐/)) {
						cur_cos = 4;
					} else if (match(low, /bulk|download|p2p|bt|thunder|下载|网盘/)) {
						cur_cos = 0;
					} else if (match(low, /shopping|website|life|employee|tools|购物|网站|生活|招聘|工具/)) {
						cur_cos = 3;
					} else {
						cur_cos = 5;
					}
				}
				/* Strip OAF numeric class prefix like "game 2 游戏" -> "游戏" */
				let oaf_cm = match(cname, /^[a-z0-9_-]+\s+[0-9]+\s+(.+)$/i);
				if (oaf_cm != null)
					cname = trim(oaf_cm[1]);
				cur_class = cname != '' ? cname : 'custom';
			}
			continue;
		}

		let line_cos = cur_cos;
		let qm = match(raw, /\s*@Q([0-7])\s*$/i);
		if (qm != null) {
			line_cos = +qm[1];
			raw = trim(substr(raw, 0, length(raw) - length(qm[0])));
		} else {
			let cm2 = match(raw, /\s*@cos=([0-7])\s*$/i);
			if (cm2 != null) {
				line_cos = +cm2[1];
				raw = trim(substr(raw, 0, length(raw) - length(cm2[0])));
			}
		}

		/* Tolerate legacy OAF trailing metadata such as "HIDE:0" or ":5:1" after ']' */
		raw = replace(raw, /\]\s*(HIDE:[0-9]+|:[0-9:]+)\s*$/i, ']');

		let raw_id = null, raw_name = null, rest = null;
		let colon_br = index(raw, ':[');
		if (colon_br > 0) {
			let head = trim(substr(raw, 0, colon_br));
			rest = trim(substr(raw, colon_br + 1));
			let h_tilde = match(head, /^([^~\s]+)~(.+)$/);
			let h_colon = h_tilde == null ? match(head, /^([^:\s]+):(.+)$/) : null;
			let h_space = (h_tilde == null && h_colon == null) ? match(head, /^([0-9a-zA-Z._-]+)\s+(.+)$/) : null;
			let hm = h_tilde || h_colon || h_space;
			if (hm != null) {
				raw_id = trim(hm[1]);
				raw_name = trim(hm[2]);
			}
		} else {
			let hdr = match(raw, /^([^:\s]+):([^:]+):(.+)$/);
			if (hdr != null) {
				raw_id = trim(hdr[1]);
				raw_name = trim(hdr[2]);
				rest = trim(hdr[3]);
			}
		}
		if (!raw_id || !raw_name || !rest) {
			push(warnings, `Line ${ln + 1}: invalid OAF rule format`);
			continue;
		}

		let aid = sanitize_token('oaf_' + raw_id, 30);
		let aname = sanitize_app_name(raw_name, 44);

		let spec = hw.split_oaf_blocks(rest);
		let block_matches = spec.blocks;
		if (spec.unclosed)
			push(warnings, `Line ${ln + 1}: unclosed '[' bracket`);

		if (!length(block_matches)) {
			push(warnings, `Line ${ln + 1}: no [...] feature spec found`);
			continue;
		}

		if (!exists(app_seen, aid)) {
			app_seen[aid] = true;
			push(apps, { id: aid, name: aname, cos: line_cos, class_name: cur_class });
		}

		for (let block in block_matches) {
			let is_semicolon = index(block, ';') >= 0;
			let sub_specs = is_semicolon ? split(block, ',') : [block];

			for (let raw_spec in sub_specs) {
				let spec = trim(raw_spec);
				if (spec == '')
					continue;

				let proto_str = '', port_str = '', uri_str = '', host_str = '', bytes_str = '';
				let had_raw_host = false;

				if (is_semicolon) {
					/*
					 * Standard OAF semicolon spec:
					 *   0:proto ; 1:sport ; 2:dport ; 3:host_url ; 4:request_url ; 5:dict ; 6:search_str ; 7:ignore
					 */
					let sf = split(spec, ';');
					proto_str = lc(trim(sf[0] ?? ''));
					let sp_s = trim(sf[1] ?? '');
					let dp_s = trim(sf[2] ?? '');
					port_str = dp_s != '' ? dp_s : sp_s;
					host_str = trim(sf[3] ?? '');
					had_raw_host = (host_str != '');
					let req_s = trim(sf[4] ?? '');
					bytes_str = trim(sf[5] ?? '');
					let search_s = trim(sf[6] ?? '');
					let ign_s = trim(sf[7] ?? '');
					if (ign_s == '1')
						continue;
					/* Strip leading ^ anchor on literal URI/host; skip unsupported regexes cleanly */
					let has_rx = (s) => index(s, '*') >= 0 || index(s, '?') >= 0 || index(s, '$') >= 0 || index(s, '(') >= 0 || index(s, '[') >= 0;
					if (req_s != '') {
						let clean_req = replace(req_s, /^\^/, '');
						if (!has_rx(clean_req))
							uri_str = clean_req;
					}
					if (uri_str == '' && search_s != '' && !has_rx(search_s))
						uri_str = search_s;
					if (host_str != '') {
						host_str = replace(host_str, /^\^/, '');
						if (has_rx(host_str))
							host_str = '';
					}
				} else {
					/*
					 * Native colon spec: proto:port:uri:host:bytes
					 * Note: byte_expr itself contains colons like "00:33|01:66", so join f[4..] back!
					 */
					let f = split(spec, ':');
					proto_str = lc(trim(f[0] ?? ''));
					port_str = trim(f[1] ?? '');
					uri_str = trim(f[2] ?? '');
					host_str = trim(f[3] ?? '');
					had_raw_host = (host_str != '');
					bytes_str = length(f) > 4 ? trim(join(':', slice(f, 4))) : '';
					/* Tolerate trailing empty fields like "::" */
					bytes_str = replace(bytes_str, /^:+|:+$/g, '');
				}

				let proto_num = 0;
				if (proto_str == 'tcp')
					proto_num = 6;
				else if (proto_str == 'udp')
					proto_num = 17;
				else if (proto_str != '' && proto_str != 'any' && proto_str != '0') {
					if (!is_semicolon)
						push(warnings, `Line ${ln + 1}: unknown proto '${proto_str}'`);
					continue;
				}

				let pmin = 0, pmax = 0;
				if (port_str != '' && port_str != '0') {
					let rm = match(port_str, /^([0-9]+)-([0-9]+)$/);
					if (rm != null) {
						pmin = parse_uint(rm[1], 1, 65535) ?? 0;
						pmax = parse_uint(rm[2], 1, 65535) ?? 0;
						if (pmin == 0 || pmax == 0 || pmin > pmax) {
							push(warnings, `Line ${ln + 1}: invalid port range '${port_str}'`);
							continue;
						}
					} else {
						let p = parse_uint(port_str, 1, 65535);
						if (p == null) {
							push(warnings, `Line ${ln + 1}: invalid port '${port_str}'`);
							continue;
						}
						pmin = p;
						pmax = p;
					}
				}

				if (host_str != '') {
					for (let dtok in split(host_str, /[|,]+/)) {
						let nd = hw.normalize_domain(dtok);
						if (nd != null) {
							push(doms, {
								cos: line_cos,
								app_id: aid,
								app_name: aname,
								domain: nd
							});
						} else if (!is_semicolon && trim(dtok) != '') {
							push(warnings, `Line ${ln + 1}: invalid host '${dtok}'`);
						}
					}
				}

				/* Never emit a port-only catch-all on 53/80/443/853 when an OAF rule's host/regex was omitted */
				let is_common_port_only = (bytes_str == '' && uri_str == '' && pmin > 0 && pmin == pmax &&
					(pmin == 53 || pmin == 80 || pmin == 443 || pmin == 853));
				let has_sig_criteria = (bytes_str != '' || uri_str != '' || (!had_raw_host && pmin > 0 && !is_common_port_only));
				if (has_sig_criteria) {
					let byte_tok = '-';
					if (bytes_str != '') {
						let ok_b = true;
						let has_neg_off = false;
						let bparts = split(bytes_str, /[|,]+/);
						let norm_b = [];
						for (let bp in bparts) {
							let tbp = trim(bp);
							if (tbp == '')
								continue;
							if (substr(tbp, 0, 1) == '-') {
								has_neg_off = true;
								break;
							}
							let bm = match(tbp, /^(0x)?([0-9a-fA-F]{1,3}):(0x)?([0-9a-fA-F]{1,2})$/i);
							if (bm == null) {
								ok_b = false;
								break;
							}
							push(norm_b, lc(bm[2]) + ':' + lc(bm[4]));
						}
						if (has_neg_off)
							continue;
						if (!ok_b || !length(norm_b)) {
							if (!is_semicolon)
								push(warnings, `Line ${ln + 1}: invalid byte offset syntax '${bytes_str}'`);
							continue;
						}
						byte_tok = join('|', slice(norm_b, 0, 8));
					}

					let lit_hex = '-';
					if (uri_str != '') {
						if (length(uri_str) > 48)
							uri_str = substr(uri_str, 0, 48);
						lit_hex = str_to_hex(uri_str);
					}

					push(sigs, {
						cos: line_cos,
						app_id: aid,
						app_name: aname,
						proto: proto_num,
						pmin,
						pmax,
						min_len: 0,
						max_len: 0,
						bytes: byte_tok,
						lit_hex
					});
				}
			}
		}
	}

	return { doms, sigs, apps, warnings };
};

export const AUDIT_CAT_SLOTS = {
	mobile_game: 1,
	pc_game: 2,
	voice_meeting: 3,
	remote_desk: 4,
	education: 5,
	im_chat: 6,
	video_live: 7,
	finance: 8,
	download_bulk: 9,
	custom: 10
};

export const AUDIT_SPECIAL_SLOTS = {
	bt_dpi: 25,
	elephant: 26,
	pps_guard: 27,
	manual: 28,
	console_game: 29,
	classify_custom: 30,
	other: 31
};

function norm_audit_label_key(lbl) {
	let s = trim('' + (lbl ?? ''));
	if (substr(s, 0, 4) == 'oaf:')
		return 'oaf_' + substr(s, 4);
	if (substr(s, 0, 4) == 'app:')
		return 'app_' + substr(s, 4);
	return s;
}

export function parse_domain_list(raw) {
	let out = [];
	let seen = {};
	if (raw == null)
		return out;
	let raw_lines = (type(raw) == 'array') ? raw : split('' + raw, /\r?\n/);
	for (let ln in raw_lines) {
		let line = trim('' + (ln ?? ''));
		if (line == '' || substr(line, 0, 1) == '#')
			continue;
		for (let tok in split(line, /[[:space:],;]+/)) {
			let s = trim(tok);
			if (s == '' || substr(s, 0, 1) == '#')
				continue;
			let u = uc(s);
			if (u == 'DOMAIN-SUFFIX' || u == 'DOMAIN-KEYWORD' || u == 'DOMAIN' || u == 'HOST-SUFFIX' || u == 'HOST')
				continue;
			s = replace(s, /^https?:\/\//i, '');
			let slash = index(s, '/');
			if (slash >= 0)
				s = substr(s, 0, slash);
			let colon = index(s, ':');
			if (colon >= 0)
				s = substr(s, 0, colon);
			s = replace(s, /^(\*\.|\+\.|\.)+/, '');
			let nd = hw.normalize_domain(s);
			if (nd != null && !exists(seen, nd)) {
				seen[nd] = true;
				push(out, nd);
			}
		}
	}
	return out;
};

function parse_port_specs(port_list) {
	let out = [];
	let seen = {};
	for (let p in (port_list || [])) {
		let s = trim('' + (p ?? ''));
		let pmin = 0, pmax = 0;
		let rm = match(s, /^([0-9]+)-([0-9]+)$/);
		if (rm != null) {
			let a = parse_uint(rm[1], 1, 65535);
			let b = parse_uint(rm[2], 1, 65535);
			if (a != null && b != null && a <= b) {
				pmin = a;
				pmax = b;
			}
		} else {
			let n = parse_uint(s, 1, 65535);
			if (n != null) {
				pmin = n;
				pmax = n;
			}
		}
		/* Never match common HTTP/HTTPS/DNS ports with port-only signatures */
		if (pmin == 0 || (pmin == pmax && (pmin == 53 || pmin == 80 || pmin == 443 || pmin == 853)))
			continue;
		let k = `${pmin}-${pmax}`;
		if (!exists(seen, k)) {
			seen[k] = true;
			push(out, { pmin, pmax });
		}
	}
	return out;
}

export function validate_custom_port_input(raw) {
	let specs = [];
	let seen = {};
	if (raw == null)
		return { ok: true, specs, canonical: '', invalid: '', error: '' };
	let toks = (type(raw) == 'array') ? raw : split(trim('' + raw), /[[:space:],;]+/);
	for (let t in toks) {
		let s = trim('' + (t ?? ''));
		if (s == '')
			continue;
		let pmin = 0, pmax = 0;
		let rm = match(s, /^([0-9]+)[-:]([0-9]+)$/);
		if (rm != null) {
			let a = parse_uint(rm[1], 1, 65535);
			let b = parse_uint(rm[2], 1, 65535);
			if (a == null || b == null || a > b)
				return { ok: false, specs: [], canonical: '', invalid: s, error: `Invalid port range: ${s}` };
			pmin = a;
			pmax = b;
		} else {
			let n = parse_uint(s, 1, 65535);
			if (n == null)
				return { ok: false, specs: [], canonical: '', invalid: s, error: `Invalid port: ${s}` };
			pmin = n;
			pmax = n;
		}
		let k = `${pmin}-${pmax}`;
		if (!exists(seen, k)) {
			if (length(specs) >= 32)
				return { ok: false, specs: [], canonical: '', invalid: s, error: 'Too many port ranges (max 32)' };
			seen[k] = true;
			push(specs, { pmin, pmax });
		}
	}
	let canonical = join(', ', map(specs, (p) => p.pmin == p.pmax ? ('' + p.pmin) : `${p.pmin}-${p.pmax}`));
	return { ok: true, specs, canonical, invalid: '', error: '' };
};

export function parse_custom_port_specs(raw) {
	let out = [];
	let seen = {};
	if (raw == null)
		return out;
	let toks = (type(raw) == 'array') ? raw : split(trim('' + raw), /[[:space:],;]+/);
	for (let t in toks) {
		let s = trim('' + (t ?? ''));
		if (s == '')
			continue;
		let pmin = 0, pmax = 0;
		let rm = match(s, /^([0-9]+)[-:]([0-9]+)$/);
		if (rm != null) {
			let a = parse_uint(rm[1], 1, 65535);
			let b = parse_uint(rm[2], 1, 65535);
			if (a != null && b != null && a <= b) {
				pmin = a;
				pmax = b;
			}
		} else {
			let n = parse_uint(s, 1, 65535);
			if (n != null) {
				pmin = n;
				pmax = n;
			}
		}
		if (pmin == 0)
			continue;
		let k = `${pmin}-${pmax}`;
		if (!exists(seen, k)) {
			if (length(out) >= 32)
				break;
			seen[k] = true;
			push(out, { pmin, pmax });
		}
	}
	return out;
};

export function normalize_app_limit_rule(sec, catalog, now_tm) {
	sec = sec || {};
	let id = trim('' + (sec['.name'] ?? sec.id ?? ''));
	let enabled = hw.is_truthy(sec.enabled ?? '1');
	let action = trim('' + (sec.action ?? 'limit')) == 'block' ? 'block' : 'limit';
	let schedule = hw.normalize_schedule(sec);
	let schedule_active = hw.is_schedule_active(schedule, now_tm);
	let effective_active = enabled && schedule_active;
	let ul_kbps = action == 'block' ? 0 : (parse_uint(sec.ul_kbps ?? '0', 0, HOSTPOL_RATE_MAX_KBPS) ?? 0);
	let dl_kbps = action == 'block' ? 0 : (parse_uint(sec.dl_kbps ?? '0', 0, HOSTPOL_RATE_MAX_KBPS) ?? 0);
	let raw_mt = trim('' + (sec.match_type ?? ''));
	let app_ids = [];
	let app_seen = {};
	let raw_apps = (type(sec.app_ids) == 'array') ? sec.app_ids : split(trim('' + (sec.app_ids ?? '')), /[[:space:],;]+/);
	for (let a in raw_apps) {
		let aid = trim('' + a);
		if (aid != '' && !exists(app_seen, aid)) {
			app_seen[aid] = true;
			push(app_ids, aid);
		}
	}
	let domains = parse_domain_list(sec.domains);
	let category = trim('' + (sec.category ?? ''));
	let dynamic_type = trim('' + (sec.dynamic_type ?? ''));
	let legacy_label = trim('' + (sec.label ?? ''));
	let raw_proto = lc(trim('' + (sec.proto ?? '')));
	let proto = (raw_proto == 'udp' || raw_proto == 'tcp' || raw_proto == 'tcp_udp') ? raw_proto : '';
	let custom_ports = parse_custom_port_specs(sec.ports);
	let ports_text = join(', ', map(custom_ports, (p) => p.pmin == p.pmax ? ('' + p.pmin) : `${p.pmin}-${p.pmax}`));

	let match_type = raw_mt;
	if (match_type != 'domain' && match_type != 'apps' && match_type != 'category' && match_type != 'dynamic' && match_type != 'proto_port') {
		if (length(app_ids) > 0) match_type = 'apps';
		else if (length(domains) > 0) match_type = 'domain';
		else if (category != '') match_type = 'category';
		else if (dynamic_type != '') match_type = 'dynamic';
		else if (proto != '' || length(custom_ports) > 0) match_type = 'proto_port';
		else match_type = 'legacy';
	}
	if (match_type == 'proto_port' && proto == '')
		proto = 'udp';

	let resolved_domains = [];
	let dom_seen = {};
	let resolved_tcp = [];
	let resolved_udp = [];
	let app_names = [];

	if (match_type == 'apps') {
		for (let aid in app_ids) {
			let ap = (catalog && catalog.by_id) ? catalog.by_id[aid] : null;
			if (!ap)
				continue;
			push(app_names, ap.name || aid);
			for (let d in (ap.domains || [])) {
				let nd = hw.normalize_domain(d);
				if (nd != null && !exists(dom_seen, nd)) {
					dom_seen[nd] = true;
					push(resolved_domains, nd);
				}
			}
			for (let tp in (ap.tcp || []))
				push(resolved_tcp, tp);
			for (let up in (ap.udp || []))
				push(resolved_udp, up);
		}
	}
	if (match_type == 'domain' || match_type == 'apps') {
		for (let nd in domains) {
			if (!exists(dom_seen, nd)) {
				dom_seen[nd] = true;
				push(resolved_domains, nd);
			}
		}
	}

	let final_tcp = [];
	let final_udp = [];
	let wildcard_udp = false;
	if (match_type == 'proto_port') {
		if (length(custom_ports) > 0) {
			if (proto == 'tcp' || proto == 'tcp_udp')
				final_tcp = custom_ports;
			if (proto == 'udp' || proto == 'tcp_udp')
				final_udp = custom_ports;
		} else if (proto == 'udp') {
			wildcard_udp = true;
			push(final_udp, { pmin: 0, pmax: 0 });
		}
	} else {
		final_tcp = parse_port_specs(resolved_tcp);
		final_udp = parse_port_specs(resolved_udp);
	}

	let name = trim('' + (sec.name ?? ''));
	if (name == '') {
		if (match_type == 'apps' && length(app_names) > 0)
			name = join(' + ', slice(app_names, 0, 3)) + (length(app_names) > 3 ? ` (+${length(app_names) - 3})` : '');
		else if (match_type == 'domain' && length(domains) > 0)
			name = domains[0] + (length(domains) > 1 ? ` (+${length(domains) - 1})` : '');
		else if (match_type == 'proto_port') {
			let plbl = proto == 'tcp_udp' ? 'TCP/UDP' : uc(proto);
			name = wildcard_udp ? 'Global UDP' : `${plbl} ${ports_text}`;
		}
		else if (match_type == 'category' && category != '')
			name = category;
		else if (match_type == 'dynamic' && dynamic_type != '')
			name = dynamic_type == 'bt_dpi' ? 'BitTorrent / P2P' : 'Elephant Bulk Transfers';
		else if (legacy_label != '')
			name = legacy_label;
		else
			name = id != '' ? id : 'App Limit';
	}

	return {
		id,
		enabled,
		action,
		name,
		match_type,
		app_ids,
		app_names,
		domains,
		proto,
		ports_text,
		custom_ports,
		wildcard_udp,
		resolved_domains,
		resolved_tcp: final_tcp,
		resolved_udp: final_udp,
		category,
		dynamic_type,
		legacy_label,
		ul_kbps,
		dl_kbps,
		schedule,
		schedule_enabled: schedule.enabled,
		schedule_days: schedule.days_text,
		schedule_start: schedule.start,
		schedule_end: schedule.end,
		schedule_active,
		effective_active
	};
};

/**
 * Assign deterministic bidirectional DPI meter audit & QoS app/domain rate-limit groups (1..31):
 *   1..10 : Built-in 10 App Signature Categories
 *  11..24 : Dedicated QoS App/Domain rate-limit rules (up to 14) -> rate-limited single apps -> OAF -> other apps
 *  25..28 : Dynamic DPI protections (BT / Elephant / PPS Guard / Manual)
 *  29..30 : Console Game / Custom Classify
 *  31     : Unclassified / Other Internet traffic
 */
export function build_audit_group_plan(app_sections, catalog, oaf_parsed, dpi_sec, app_limit_sections, now_tm) {
	let labels = {};
	let cat_to_grp = {};
	let oaf_to_grp = {};
	let app_to_grp = {};
	let limit_to_grp = {};
	let custom_limits = [];
	let blocked_rules = [];
	let blocked_grps = {};
	let blocked_cats = {};
	let block_to_aid = {};
	let rates = {};

	let parse_rate = (v) => {
		let n = parse_uint(v ?? '0', 0, HOSTPOL_RATE_MAX_KBPS);
		return n != null ? n : 0;
	};
	let set_rate = (grp, ul, dl) => {
		let gk = '' + grp;
		if (ul > 0 || dl > 0)
			rates[gk] = { ul_kbps: ul, dl_kbps: dl };
		else if (exists(rates, gk))
			delete rates[gk];
	};

	let cat_names = {
		mobile_game: 'mobile_game',
		pc_game: 'pc_game',
		voice_meeting: 'voice_meeting',
		remote_desk: 'remote_desk',
		education: 'education',
		im_chat: 'im_chat',
		video_live: 'video_live',
		finance: 'finance',
		download_bulk: 'download_bulk',
		custom: 'custom'
	};
	for (let cid in keys(AUDIT_CAT_SLOTS)) {
		let g = AUDIT_CAT_SLOTS[cid];
		cat_to_grp[cid] = g;
		labels['' + g] = cat_names[cid];
	}

	let norm_limits = [];
	for (let lsec in (app_limit_sections || []))
		push(norm_limits, normalize_app_limit_rule(lsec, catalog, now_tm));

	let next_slot = 11;

	/* Priority 0: Blocked custom app/domain/proto_port rules (handled directly in kernel DPI, zero meter slots consumed) */
	for (let i = 0; i < length(norm_limits); i++) {
		let lr = norm_limits[i];
		if (!lr.effective_active || lr.action != 'block' || (lr.match_type != 'domain' && lr.match_type != 'apps' && lr.match_type != 'proto_port'))
			continue;
		if (!length(lr.resolved_domains) && !length(lr.resolved_tcp) && !length(lr.resolved_udp))
			continue;
		let key_id = lr.id != '' ? lr.id : ('rule_' + (i + 1));
		if (exists(block_to_aid, key_id))
			continue;
		let aid = sanitize_token('blk_' + key_id, 30);
		block_to_aid[key_id] = aid;
		push(blocked_rules, {
			...lr,
			id: key_id,
			app_id: aid
		});
	}

	/* Priority 1a: Active custom QoS App/Domain/Proto-Port rate-limit rules (with UL or DL limit) */
	/* Priority 1b: Active custom QoS App/Domain/Proto-Port monitoring-only rules (0/0) */
	for (let pass = 0; pass < 2; pass++) {
		for (let i = 0; i < length(norm_limits); i++) {
			if (next_slot > 24)
				break;
			let lr = norm_limits[i];
			if (!lr.effective_active || lr.action == 'block' || (lr.match_type != 'domain' && lr.match_type != 'apps' && lr.match_type != 'proto_port'))
				continue;
			let has_cap = (lr.ul_kbps > 0 || lr.dl_kbps > 0);
			if ((pass == 0 && !has_cap) || (pass == 1 && has_cap))
				continue;
			if (!length(lr.resolved_domains) && !length(lr.resolved_tcp) && !length(lr.resolved_udp))
				continue;
			let key_id = lr.id != '' ? lr.id : ('rule_' + (i + 1));
			if (exists(limit_to_grp, key_id))
				continue;
			let lbl = sanitize_token('lim_' + key_id, 30);
			limit_to_grp[key_id] = next_slot;
			labels['' + next_slot] = lbl;
			push(custom_limits, {
				...lr,
				id: key_id,
				grp: next_slot,
				label: lbl
			});
			if (has_cap)
				set_rate(next_slot, lr.ul_kbps, lr.dl_kbps);
			next_slot++;
		}
	}

	/* Priority 2: Legacy single-app app_rule entries that carry an explicit hardware rate limit */
	for (let sec in (app_sections || [])) {
		if (next_slot > 24)
			break;
		if (!hw.is_truthy(sec.enabled ?? '1') || sec.match_type != 'app')
			continue;
		let ul = parse_rate(sec.ul_kbps);
		let dl = parse_rate(sec.dl_kbps);
		if (ul == 0 && dl == 0)
			continue;
		let aid = trim('' + (sec.app_id ?? ''));
		if (aid == '' || exists(app_to_grp, aid))
			continue;
		app_to_grp[aid] = next_slot;
		labels['' + next_slot] = sanitize_token('app:' + aid, 30);
		next_slot++;
	}
	/* Priority 3: OpenAppFilter (custom_oaf.cfg) apps */
	for (let oa in ((oaf_parsed && oaf_parsed.apps) || [])) {
		if (next_slot > 24)
			break;
		if (!oa || !oa.id || exists(oaf_to_grp, oa.id))
			continue;
		oaf_to_grp[oa.id] = next_slot;
		labels['' + next_slot] = sanitize_token('oaf:' + (oa.name || oa.id), 30);
		next_slot++;
	}
	/* Priority 4: Remaining single-app rules */
	for (let sec in (app_sections || [])) {
		if (next_slot > 24)
			break;
		if (!hw.is_truthy(sec.enabled ?? '1') || sec.match_type != 'app')
			continue;
		let aid = trim('' + (sec.app_id ?? ''));
		if (aid == '' || exists(app_to_grp, aid))
			continue;
		app_to_grp[aid] = next_slot;
		labels['' + next_slot] = sanitize_token('app:' + aid, 30);
		next_slot++;
	}

	labels['25'] = 'bt_dpi';
	labels['26'] = 'elephant';
	labels['27'] = 'pps_guard';
	labels['28'] = 'manual';
	labels['29'] = 'console_game';
	labels['30'] = 'classify_custom';
	labels['31'] = 'other';

	/* Build label -> group lookup for rate resolution */
	let lbl_to_grp = {};
	for (let gk in keys(labels))
		lbl_to_grp[norm_audit_label_key(labels[gk])] = +gk;

	/* Source 1: Legacy app_rule UL/DL hardware rate limits */
	for (let sec in (app_sections || [])) {
		if (!hw.is_truthy(sec.enabled ?? '1'))
			continue;
		let ul = parse_rate(sec.ul_kbps);
		let dl = parse_rate(sec.dl_kbps);
		if (ul == 0 && dl == 0)
			continue;
		let mtype = sec.match_type == 'app' ? 'app' : 'category';
		let g = 0;
		if (mtype == 'app') {
			let aid = trim('' + (sec.app_id ?? ''));
			g = app_to_grp[aid] || 0;
		} else {
			let cid = trim('' + (sec.category ?? ''));
			g = cat_to_grp[cid] || 0;
		}
		if (g > 0)
			set_rate(g, ul, dl);
	}

	/* Source 2: Dynamic DPI engine hardware rate limits (BT/P2P & Elephant) */
	if (dpi_sec && type(dpi_sec) == 'object') {
		let bt_ul = parse_rate(dpi_sec.bt_ul_kbps);
		let bt_dl = parse_rate(dpi_sec.bt_dl_kbps);
		if (bt_ul > 0 || bt_dl > 0)
			set_rate(25, bt_ul, bt_dl);
		let el_ul = parse_rate(dpi_sec.elephant_ul_kbps);
		let el_dl = parse_rate(dpi_sec.elephant_dl_kbps);
		if (el_ul > 0 || el_dl > 0)
			set_rate(26, el_ul, el_dl);
	}

	/* Source 3: Dedicated QoS app_limit rules (category / dynamic / legacy label overrides) */
	for (let i = 0; i < length(norm_limits); i++) {
		let lr = norm_limits[i];
		if (!lr.effective_active)
			continue;
		let key_id = lr.id != '' ? lr.id : ('rule_' + (i + 1));
		if (lr.match_type == 'category') {
			let g = cat_to_grp[lr.category] || 0;
			if (g > 0) {
				limit_to_grp[key_id] = g;
				if (lr.action == 'block') {
					blocked_grps['' + g] = true;
					blocked_cats[lr.category] = true;
				} else if (lr.ul_kbps > 0 || lr.dl_kbps > 0) {
					set_rate(g, lr.ul_kbps, lr.dl_kbps);
				}
			}
		} else if (lr.match_type == 'dynamic') {
			let g = lr.dynamic_type == 'bt_dpi' ? 25 : (lr.dynamic_type == 'elephant' ? 26 : 0);
			if (g > 0) {
				limit_to_grp[key_id] = g;
				if (lr.action == 'block') {
					blocked_grps['' + g] = true;
				} else if (lr.ul_kbps > 0 || lr.dl_kbps > 0) {
					set_rate(g, lr.ul_kbps, lr.dl_kbps);
				}
			}
		} else if (lr.match_type == 'legacy') {
			let lk = norm_audit_label_key(lr.legacy_label);
			if (lk != '' && exists(lbl_to_grp, lk)) {
				let g = lbl_to_grp[lk];
				limit_to_grp[key_id] = g;
				if (lr.action == 'block')
					blocked_grps['' + g] = true;
				else if (lr.ul_kbps > 0 || lr.dl_kbps > 0)
					set_rate(g, lr.ul_kbps, lr.dl_kbps);
			}
		}
	}

	return {
		labels,
		cat_to_grp,
		oaf_to_grp,
		app_to_grp,
		limit_to_grp,
		custom_limits,
		blocked_rules,
		blocked_grps,
		blocked_cats,
		block_to_aid,
		custom_slots_used: length(custom_limits),
		custom_slots_max: 14,
		rates,
		has_rate_limits: length(keys(rates)) > 0,
		has_custom_limits: length(custom_limits) > 0,
		has_blocks: length(blocked_rules) > 0 || length(keys(blocked_grps)) > 0,
		block_bt: exists(blocked_grps, '25'),
		block_elephant: exists(blocked_grps, '26')
	};
};

/**
 * Compile QoS App/Domain rate-limit rules + custom_oaf.cfg + UCI app_rules + exempt IPs
 * into a transactional /proc/airoha_dpi/rules payload.
 * Precedence (highest first in domain hash table):
 *   1. Custom QoS App/Domain rate-limit rules (app_limit: domain / apps) — preserves QoS CoS if matched
 *   2. Native OpenAppFilter (custom_oaf.cfg) rules
 *   3. Single-app UCI app_rule entries (overrides category rules)
 *   4. Category UCI app_rule entries
 *   5. Remaining catalog apps (when hardware behavior audit is enabled, cos=255)
 */
export function build_dpi_rules_payload(enabled, app_sections, catalog, oaf_text, exempt_ips, audit_enabled, dpi_sec, app_limit_sections, caps, now_tm) {
	let lines = ['begin'];
	let warnings = [];
	let dom_seen = {};
	let dom_count = 0;
	let sig_count = 0;
	let exempt_count = 0;
	let block_dom_count = 0;
	let block_sig_count = 0;
	let block_grp_count = 0;
	let dom_cap = (caps && type(caps.dom_cap) == 'int' && caps.dom_cap > 0) ? caps.dom_cap : DPI_MAX_DOM_RULES;
	let sig_cap = (caps && type(caps.sig_cap) == 'int' && caps.sig_cap > 0) ? caps.sig_cap : DPI_MAX_SIG_RULES;
	let eff_now = now_tm || (caps && caps.now_tm) || null;

	let eff_app_secs = enabled ? app_sections : [];
	let eff_dpi_sec = enabled ? dpi_sec : null;
	let eff_limits = enabled ? (app_limit_sections || []) : [];
	let has_explicit_limits = false;
	for (let lsec in eff_limits) {
		if (hw.is_truthy(lsec.enabled ?? '1') && hw.is_schedule_active(hw.normalize_schedule(lsec), eff_now)) {
			has_explicit_limits = true;
			break;
		}
	}

	if (!enabled && !audit_enabled) {
		push(lines, 'commit');
		return {
			payload: join('\n', lines) + '\n',
			dom_count: 0, sig_count: 0, exempt_count: 0, warnings,
			audit_plan: build_audit_group_plan([], null, null, null, [], eff_now)
		};
	}

	let oaf = parse_oaf_config(oaf_text || '', 5);
	for (let w in oaf.warnings)
		push(warnings, w);

	if (catalog == null)
		catalog = hw.load_app_catalog();
	let audit_plan = build_audit_group_plan(eff_app_secs, catalog, oaf, eff_dpi_sec, eff_limits, eff_now);

	/* Pre-compute desired QoS CoS by domain/app so group rate-limit rules preserve VoQ priority */
	let cos_by_dom = {};
	let cos_by_app = {};
	if (enabled) {
		for (let sec in (eff_app_secs || [])) {
			if (!hw.is_truthy(sec.enabled ?? '1') || sec.match_type == 'app')
				continue;
			let cos = hw.parse_uint(sec.cos, 0, COS_MAX);
			if (cos == null) continue;
			let cid = trim('' + (sec.category ?? ''));
			for (let app in ((catalog && catalog.by_cat && catalog.by_cat[cid]) || [])) {
				cos_by_app[app.id] = cos;
				for (let dom in (app.domains || [])) {
					let nd = hw.normalize_domain(dom);
					if (nd != null) cos_by_dom[nd] = cos;
				}
			}
		}
		for (let sec in (eff_app_secs || [])) {
			if (!hw.is_truthy(sec.enabled ?? '1') || sec.match_type != 'app')
				continue;
			let cos = hw.parse_uint(sec.cos, 0, COS_MAX);
			if (cos == null) continue;
			let aid = trim('' + (sec.app_id ?? ''));
			let app = (catalog && catalog.by_id) ? catalog.by_id[aid] : null;
			if (!app) continue;
			cos_by_app[app.id] = cos;
			for (let dom in (app.domains || [])) {
				let nd = hw.normalize_domain(dom);
				if (nd != null) cos_by_dom[nd] = cos;
			}
		}
		for (let od in oaf.doms)
			cos_by_dom[od.domain] = od.cos;
	}

	/* 0. Absolute highest priority: App / Domain / Category / Dynamic Blocklist rules */
	for (let gk in keys(audit_plan.blocked_grps || {})) {
		push(lines, `bgrp ${gk}`);
		block_grp_count++;
	}
	for (let br in (audit_plan.blocked_rules || [])) {
		let aid = sanitize_token(br.app_id || ('blk_' + br.id), 30);
		let aname = sanitize_app_name(br.name || aid, 44);
		for (let nd in (br.resolved_domains || [])) {
			if (dom_count >= dom_cap || exists(dom_seen, nd))
				continue;
			dom_seen[nd] = true;
			push(lines, `bdom ${aid} ${aname} ${nd} 0`);
			dom_count++;
			block_dom_count++;
		}
		for (let tp in (br.resolved_tcp || [])) {
			if (sig_count >= sig_cap)
				break;
			push(lines, `bsig ${aid} ${aname} 6 ${tp.pmin} ${tp.pmax} 0 0 - - 0`);
			sig_count++;
			block_sig_count++;
		}
		for (let up in (br.resolved_udp || [])) {
			if (sig_count >= sig_cap)
				break;
			push(lines, `bsig ${aid} ${aname} 17 ${up.pmin} ${up.pmax} 0 0 - - 0`);
			sig_count++;
			block_sig_count++;
		}
	}
	for (let cid in keys(audit_plan.blocked_cats || {})) {
		let cgrp = audit_plan.cat_to_grp[cid] || 0;
		for (let app in ((catalog && catalog.by_cat && catalog.by_cat[cid]) || [])) {
			let aid = sanitize_token('cat_' + app.id, 30);
			let aname = sanitize_app_name(app.name || app.id, 44);
			for (let dom in (app.domains || [])) {
				let nd = hw.normalize_domain(dom);
				if (nd == null || exists(dom_seen, nd) || dom_count >= dom_cap)
					continue;
				dom_seen[nd] = true;
				push(lines, `bdom ${aid} ${aname} ${nd} ${cgrp}`);
				dom_count++;
				block_dom_count++;
			}
			for (let tp in parse_port_specs(app.tcp || [])) {
				if (sig_count >= sig_cap)
					break;
				push(lines, `bsig ${aid} ${aname} 6 ${tp.pmin} ${tp.pmax} 0 0 - - ${cgrp}`);
				sig_count++;
				block_sig_count++;
			}
			for (let up in parse_port_specs(app.udp || [])) {
				if (sig_count >= sig_cap)
					break;
				push(lines, `bsig ${aid} ${aname} 17 ${up.pmin} ${up.pmax} 0 0 - - ${cgrp}`);
				sig_count++;
				block_sig_count++;
			}
		}
	}

	/* 1. Highest priority (non-block): Custom QoS App / Domain rate-limit rules (meter slots 11..24) */
	for (let cl in (audit_plan.custom_limits || [])) {
		let aid = sanitize_token(cl.label || ('lim_' + cl.grp), 30);
		let aname = sanitize_app_name(cl.name || aid, 44);
		let grp = cl.grp;
		let rule_cos = 255;
		for (let sel_id in (cl.app_ids || [])) {
			if (exists(cos_by_app, sel_id)) {
				rule_cos = cos_by_app[sel_id];
				break;
			}
		}
		for (let nd in (cl.resolved_domains || [])) {
			if (dom_count >= dom_cap || exists(dom_seen, nd))
				continue;
			dom_seen[nd] = true;
			let dcos = exists(cos_by_dom, nd) ? cos_by_dom[nd] : rule_cos;
			push(lines, `dom ${dcos} ${aid} ${aname} ${nd} ${grp}`);
			dom_count++;
		}
		for (let tp in (cl.resolved_tcp || [])) {
			if (sig_count >= sig_cap)
				break;
			push(lines, `sig ${rule_cos} ${aid} ${aname} 6 ${tp.pmin} ${tp.pmax} 0 0 - - ${grp}`);
			sig_count++;
		}
		for (let up in (cl.resolved_udp || [])) {
			if (sig_count >= sig_cap)
				break;
			push(lines, `sig ${rule_cos} ${aid} ${aname} 17 ${up.pmin} ${up.pmax} 0 0 - - ${grp}`);
			sig_count++;
		}
	}

	/* 2. Native OAF custom rules for domains & byte offsets not owned by custom app_limit */
	for (let d in oaf.doms) {
		if (dom_count >= dom_cap || exists(dom_seen, d.domain))
			continue;
		dom_seen[d.domain] = true;
		let grp = audit_plan.oaf_to_grp[d.app_id] || 0;
		let line = `dom ${d.cos} ${d.app_id} ${d.app_name} ${d.domain}` + (grp > 0 ? ` ${grp}` : '');
		push(lines, line);
		dom_count++;
	}
	for (let s in oaf.sigs) {
		if (sig_count >= sig_cap)
			break;
		let grp = audit_plan.oaf_to_grp[s.app_id] || 0;
		let line = `sig ${s.cos} ${s.app_id} ${s.app_name} ${s.proto} ${s.pmin} ${s.pmax} ${s.min_len} ${s.max_len} ${s.bytes} ${s.lit_hex}` + (grp > 0 ? ` ${grp}` : '');
		push(lines, line);
		sig_count++;
	}

	/* 3. Active UCI app_rule entries: emit single-app rules BEFORE category rules so single apps override categories */
	let active_app_ids = {};
	if (enabled) {
		for (let pass = 0; pass < 2; pass++) {
			for (let sec in (eff_app_secs || [])) {
				if (!hw.is_truthy(sec.enabled ?? '1'))
					continue;
				let mtype = sec.match_type == 'app' ? 'app' : 'category';
				if ((pass == 0 && mtype != 'app') || (pass == 1 && mtype != 'category'))
					continue;
				let cos = hw.parse_uint(sec.cos, 0, COS_MAX);
				if (cos == null)
					continue;
				let matched = [];
				if (mtype == 'app') {
					let aid = trim('' + (sec.app_id ?? ''));
					if (aid != '' && exists(catalog.by_id, aid))
						push(matched, catalog.by_id[aid]);
				} else {
					let cid = trim('' + (sec.category ?? ''));
					if (cid != '' && exists(catalog.by_cat, cid))
						matched = catalog.by_cat[cid];
				}

				for (let app in matched) {
					active_app_ids[app.id] = true;
					let aid = sanitize_token('cat_' + app.id, 30);
					let aname = sanitize_app_name(app.name || app.id, 44);
					let grp = audit_plan.app_to_grp[app.id] || audit_plan.cat_to_grp[app.cat] || 10;
					for (let dom in (app.domains || [])) {
						let nd = hw.normalize_domain(dom);
						if (nd == null || exists(dom_seen, nd) || dom_count >= dom_cap)
							continue;
						dom_seen[nd] = true;
						push(lines, `dom ${cos} ${aid} ${aname} ${nd} ${grp}`);
						dom_count++;
					}
				}
			}
		}
	}

	/* 4. When hardware behavior audit is enabled, also feed remaining catalog apps
	 *    with cos=255 so every major app/category is accurately audited without altering VoQ priority.
	 */
	if (audit_enabled && catalog && catalog.apps) {
		for (let app in catalog.apps) {
			if (exists(active_app_ids, app.id))
				continue;
			let aid = sanitize_token('cat_' + app.id, 30);
			let aname = sanitize_app_name(app.name || app.id, 44);
			let grp = audit_plan.cat_to_grp[app.cat] || 10;
			for (let dom in (app.domains || [])) {
				let nd = hw.normalize_domain(dom);
				if (nd == null || exists(dom_seen, nd) || dom_count >= dom_cap)
					continue;
				dom_seen[nd] = true;
				push(lines, `dom 255 ${aid} ${aname} ${nd} ${grp}`);
				dom_count++;
			}
		}
	}

	/* 5. Exempt CIDRs (console game devices / explicit allowlist from bulk demotion) */
	for (let raw_ip in (exempt_ips || [])) {
		if (exempt_count >= 64)
			break;
		let n = hw.normalize_ip(raw_ip);
		if (n == null)
			continue;
		let slash = index(n.value, '/');
		let ip_part = slash >= 0 ? substr(n.value, 0, slash) : n.value;
		let pfx = slash >= 0 ? +substr(n.value, slash + 1) : (n.family == 'ip' ? 32 : 128);
		let fam_num = n.family == 'ip' ? 4 : 6;
		push(lines, `exempt ${fam_num} ${ip_part} ${pfx}`);
		exempt_count++;
	}

	push(lines, 'commit');
	return {
		payload: join('\n', lines) + '\n',
		dom_count,
		sig_count,
		dom_cap,
		sig_cap,
		exempt_count,
		block_dom_count,
		block_sig_count,
		block_grp_count,
		warnings,
		audit_plan
	};
};

function build_single_nft_stmt(fam, l4proto, src_ip, dst_ip, sport, dport, dscp, dscp_set, mac, cos, tag, extra_mark_hex, lock_done) {
	if (fam != 'ip' && fam != 'ip6')
		return null;
	if (l4proto != 'any' && l4proto != 'tcp' && l4proto != 'udp' && l4proto != 'icmp')
		return null;
	if (dscp != null && (type(dscp) != 'int' || dscp < 0 || dscp > 63))
		return null;
	if (dscp_set != null && (type(dscp_set) != 'int' || dscp_set < 0 || dscp_set > 63))
		return null;
	if (mac != null && hw.normalize_mac(mac) == null)
		return null;
	let parts = [];

	if (fam == 'ip' || fam == 'ip6')
		push(parts, `meta nfproto ${fam == 'ip' ? 'ipv4' : 'ipv6'}`);
	if (mac != null)
		push(parts, `ether saddr ${mac}`);
	if (dscp != null)
		push(parts, `${fam} dscp ${dscp}`);
	if (src_ip != null)
		push(parts, render_ip_match(fam, 'saddr', src_ip));
	if (dst_ip != null)
		push(parts, render_ip_match(fam, 'daddr', dst_ip));

	if (l4proto == 'icmp') {
		push(parts, `meta l4proto ${fam == 'ip6' ? 'ipv6-icmp' : 'icmp'}`);
	} else if (l4proto == 'tcp' || l4proto == 'udp') {
		push(parts, `meta l4proto ${l4proto}`);
		if (sport != null)
			push(parts, render_port_match(l4proto, 'sport', sport));
		if (dport != null)
			push(parts, render_port_match(l4proto, 'dport', dport));
	}

	if (!length(parts))
		return null;

	if (dscp_set != null)
		push(parts, `${fam} dscp set ${dscp_set}`);

	/*
	 * When DPI/SNI inspection window is active (lock_done == false), pin CoS via
	 * DPI_MARK_MANUAL without setting DPI_MARK_DONE on packet 1 so kmod-airoha-dpi
	 * still inspects TLS/QUIC/HTTP L7 handshakes for blocklists, group limits & audit.
	 */
	let m_bits = (lock_done === false ? DPI_MARK_MANUAL : DPI_MARK_DONE) |
		DPI_MARK_COS_VALID | ((cos & 7) << DPI_MARK_COS_SHIFT);
	if (extra_mark_hex)
		m_bits |= extra_mark_hex;
	push(parts, sprintf('ct mark set ct mark & 0x00ffffff | 0x%08x', m_bits));
	push(parts, `counter meta priority set 0:${cos} return`);
	push(parts, `comment "${tag}"`);
	return '\t\t' + join(' ', parts);
}

/**
 * Render fw4-includable nftables chain snippet (airoha_qos_mangle).
 * Full pipeline precedence:
 *   0. Optional Global WAN DSCP Scrubbing
 *   1. Manual Cockpit Override (DPI_MARK_MANUAL)
 *   2. Console Game One-Click Boost (UDP != 80,443 + EXEMPT)
 *   3. User Custom Classify Rules (IPv6 suffix mask + != port exclusion)
 *   4. Kernel DPI Classification Sync (TLS SNI / HTTP / OAF / BT / Elephant / PPS Guard)
 *   5. App Signature Catalog (dnsmasq nftsets + ports)
 *   6. Pure TCP ACK Boost
 *   7. Web Multi-Queue jhash Balancing (Q4 / Q3 / Q2)
 *   8. Small-Packet Interactive Priority
 *   9. Baseline Default CoS
 */
export function build_nft_rules(enabled, classify_sections, global_sec, app_sections, catalog, dpi_sec, console_sections, keep_sni_window, skip_dom_nftset) {
	let warnings = [];
	let stmts = [];
	let seen = {};
	global_sec = global_sec || {};
	dpi_sec = dpi_sec || {};

	if (!enabled) {
		return {
			content: '# Managed by luci-app-airoha-qos (disabled)\n',
			rule_count: 0,
			warnings,
			dnsmasq_conf: '',
			active_cos_sets: [],
			app_domain_count: 0,
			app_port_count: 0
		};
	}

	/* 0. Optional Global WAN DSCP Scrubbing (wash untrusted ISP DSCP to CS0) */
	if (hw.is_truthy(global_sec.dscp_scrub_wan ?? '0')) {
		let wan_if = trim('' + (global_sec.wan_ifname ?? 'pppoe-wan'));
		if (!hw.valid_netdev_name(wan_if))
			wan_if = 'pppoe-wan';
		push(stmts, `\t\tiifname "${wan_if}" meta nfproto ipv4 ip dscp != 0 counter ip dscp set 0 comment "airoha-qos:__dscp_scrub"`);
		push(stmts, `\t\tiifname "${wan_if}" meta nfproto ipv6 ip6 dscp != 0 counter ip6 dscp set 0 comment "airoha-qos:__dscp_scrub"`);
	}

	/* 1. Manual Cockpit Reclassify Override (highest precedence) */
	for (let c = 7; c >= 0; c--) {
		let val = DPI_MARK_MANUAL | DPI_MARK_COS_VALID | (c << DPI_MARK_COS_SHIFT);
		push(stmts, sprintf('\t\tct mark & 0x1f000000 == 0x%08x counter meta priority set 0:%d return comment "airoha-qos:__manual_q%d"', val, c, c));
	}

	let wait_for_sni = !!keep_sni_window ||
		(hw.is_truthy(dpi_sec.enabled ?? '1') && hw.is_truthy(dpi_sec.delay_offload ?? '1'));

	/* 2. Console Game One-Click Boost (UDP != 80,443 -> Q6 + Exempt) */
	for (let csec in (console_sections || [])) {
		if (!hw.is_truthy(csec.enabled ?? '1'))
			continue;
		let cname = sanitize_comment(csec['.name'] || 'console');
		let cos = hw.parse_uint(csec.cos ?? '6', 0, COS_MAX) ?? 6;
		let mac = trim('' + (csec.mac ?? '')) != '' ? hw.normalize_mac(csec.mac) : null;
		let ip_obj = trim('' + (csec.ip ?? '')) != '' ? normalize_ip_ext(csec.ip) : null;
		if (mac == null && ip_obj == null)
			continue;
		let excl = format_port_expr_ext(csec.exclude_ports ?? '!=80,443') || { expr: '{ 80, 443 }', negate: true };
		let fams = ip_obj != null ? [ip_obj.family] : ['ip', 'ip6'];
		let tag = 'airoha-qos:__console_' + cname;
		for (let fam in fams) {
			let s1 = build_single_nft_stmt(fam, 'udp', ip_obj, null, null, excl, null, null, mac, cos, tag, DPI_MARK_EXEMPT, !wait_for_sni);
			if (s1 && !exists(seen, s1)) { seen[s1] = true; push(stmts, s1); }
			if (ip_obj != null) {
				let s2 = build_single_nft_stmt(fam, 'udp', null, ip_obj, excl, null, null, null, null, cos, tag, DPI_MARK_EXEMPT, !wait_for_sni);
				if (s2 && !exists(seen, s2)) { seen[s2] = true; push(stmts, s2); }
			}
		}
	}

	/* 3. User Custom Classify Rules (IPv6 suffix mask + != port exclusion) */
	for (let sec in (classify_sections || [])) {
		if (!hw.is_truthy(sec.enabled ?? '1'))
			continue;
		let sec_name = sanitize_comment(sec['.name'] || 'cls');
		let cos = hw.parse_uint(sec.cos, 0, COS_MAX);
		if (cos == null) {
			push(warnings, `Classify rule '${sec_name}' skipped: invalid CoS`);
			continue;
		}
		let req_fam = lc(trim('' + (sec.family ?? 'any')));
		if (req_fam == '')
			req_fam = 'any';
		if (req_fam != 'any' && req_fam != 'ip' && req_fam != 'ip6') {
			push(warnings, `Classify rule '${sec_name}' skipped: invalid family '${sanitize_comment(sec.family)}'`);
			continue;
		}
		let sip = null, dip = null, ip_fam = null;
		if (trim('' + (sec.src_ip ?? '')) != '') {
			sip = normalize_ip_ext(sec.src_ip);
			if (sip == null) {
				push(warnings, `Classify rule '${sec_name}' skipped: invalid src_ip '${sanitize_comment(sec.src_ip)}'`);
				continue;
			}
			ip_fam = sip.family;
		}
		if (trim('' + (sec.dst_ip ?? '')) != '') {
			dip = normalize_ip_ext(sec.dst_ip);
			if (dip == null || (ip_fam != null && ip_fam != dip.family)) {
				push(warnings, `Classify rule '${sec_name}' skipped: invalid dst_ip`);
				continue;
			}
			ip_fam = dip.family;
		}
		if (ip_fam != null && req_fam != 'any' && req_fam != ip_fam) {
			push(warnings, `Classify rule '${sec_name}' skipped: family mismatch`);
			continue;
		}

		let sport = null, dport = null;
		if (trim('' + (sec.src_port ?? '')) != '') {
			sport = format_port_expr_ext(sec.src_port);
			if (sport == null) {
				push(warnings, `Classify rule '${sec_name}' skipped: invalid src_port`);
				continue;
			}
		}
		if (trim('' + (sec.dst_port ?? '')) != '') {
			dport = format_port_expr_ext(sec.dst_port);
			if (dport == null) {
				push(warnings, `Classify rule '${sec_name}' skipped: invalid dst_port`);
				continue;
			}
		}

		let dscp = null;
		if (trim('' + (sec.dscp ?? '')) != '') {
			dscp = hw.parse_dscp(sec.dscp);
			if (dscp == null) {
				push(warnings, `Classify rule '${sec_name}' skipped: invalid dscp`);
				continue;
			}
		}
		let dscp_set = null;
		if (trim('' + (sec.dscp_set ?? '')) != '') {
			dscp_set = hw.parse_dscp(sec.dscp_set);
			if (dscp_set == null) {
				push(warnings, `Classify rule '${sec_name}' skipped: invalid dscp_set`);
				continue;
			}
		}
		let mac = null;
		if (trim('' + (sec.src_mac ?? '')) != '') {
			mac = hw.normalize_mac(sec.src_mac);
			if (mac == null) {
				push(warnings, `Classify rule '${sec_name}' skipped: invalid src_mac`);
				continue;
			}
		}
		let proto = lc(trim('' + (sec.proto ?? 'any')));
		if (proto == '')
			proto = 'any';
		if (proto != 'any' && proto != 'tcp' && proto != 'udp' && proto != 'tcp_udp' && proto != 'icmp') {
			push(warnings, `Classify rule '${sec_name}' skipped: invalid proto '${sanitize_comment(sec.proto)}'`);
			continue;
		}
		if ((sport != null || dport != null) && proto == 'icmp') {
			push(warnings, `Classify rule '${sec_name}' skipped: ICMP does not support ports`);
			continue;
		}
		if ((sport != null || dport != null) && proto == 'any')
			proto = 'tcp_udp';
		let direction = sec.direction ?? 'both';
		if (direction != 'both' && direction != 'src' && direction != 'dst' && direction != 'fwd')
			direction = 'both';
		let fams = ip_fam != null ? [ip_fam] : (req_fam == 'any' ? ['ip', 'ip6'] : [req_fam]);
		let l4_list = proto == 'tcp_udp' ? ['tcp', 'udp'] : [proto];
		let dirs = ['fwd'];
		if (direction == 'both' && (sip != dip || sport != dport))
			push(dirs, 'rev');
		let extra_mark = hw.is_truthy(sec.exempt ?? '0') ? DPI_MARK_EXEMPT : 0;
		let tag = 'airoha-qos:' + sec_name;

		for (let fam in fams) {
			for (let l4 in l4_list) {
				for (let d in dirs) {
					let s = build_single_nft_stmt(
						fam, l4,
						d == 'fwd' ? sip : dip,
						d == 'fwd' ? dip : sip,
						d == 'fwd' ? sport : dport,
						d == 'fwd' ? dport : sport,
						dscp, dscp_set,
						d == 'fwd' ? mac : null,
						cos, tag, extra_mark, !wait_for_sni
					);
					if (s && !exists(seen, s)) {
						seen[s] = true;
						push(stmts, s);
					}
				}
			}
		}
	}

	/* 4. Kernel First-Packet DPI Classification Sync (TLS SNI / HTTP / OAF / BT / Elephant) */
	if (hw.is_truthy(dpi_sec.enabled ?? '1')) {
		for (let c = 7; c >= 0; c--) {
			let val = DPI_MARK_COS_VALID | (c << DPI_MARK_COS_SHIFT);
			push(stmts, sprintf('\t\tct mark & 0x0f000000 == 0x%08x counter meta priority set 0:%d return comment "airoha-qos:__dpi_q%d"', val, c, c));
		}
	}

	/* 5. App Signature Catalog (dnsmasq nftsets + port rules) */
	let no_dom_nftset = !!skip_dom_nftset;
	let app_plan = hw.build_app_plan(enabled, app_sections, catalog);
	for (let w in app_plan.warnings)
		push(warnings, w);
	for (let s in app_plan.rule_stmts) {
		if (no_dom_nftset && index(s, '__app_dom_c') >= 0)
			continue;
		let s2 = replace(s, 'airoha-qos:', 'airoha-qos:');
		s2 = replace(s2, 'airoha_qos_app_', 'airoha_qos_app_');
		/*
		 * Never stamp DPI_MARK_DONE on packet 1 (TCP SYN) when DPI/SNI inspection
		 * is active: let kmod-airoha-dpi inspect TLS/QUIC ClientHello first so
		 * per-domain / per-app group rate limits & audit groups bind accurately!
		 */
		if (!wait_for_sni) {
			if (index(s2, 'ct mark set ct mark & 0xf0ffffff | 0x0') >= 0)
				s2 = replace(s2, 'ct mark set ct mark & 0xf0ffffff | 0x0', 'ct mark set ct mark & 0x70ffffff | 0x8');
			else
				s2 = replace(s2, ' counter meta priority set ', ' ct mark set ct mark | 0x80000000 counter meta priority set ');
		}
		if (!exists(seen, s2)) {
			seen[s2] = true;
			push(stmts, s2);
		}
	}

	/* 6. Pure TCP ACK Boost (uplink ACK protection during saturated downloads) */
	if (hw.is_truthy(global_sec.pure_ack_boost ?? '1')) {
		let ack_cos = hw.parse_uint(global_sec.pure_ack_cos ?? '6', 0, COS_MAX) ?? 6;
		push(stmts, `\t\tmeta l4proto tcp tcp flags & (fin | syn | rst | psh | ack) == ack meta length <= 80 counter meta priority set 0:${ack_cos} return comment "airoha-qos:__pure_ack"`);
	}

	/* 7. Web Multi-Queue Hash Balancing (spread unclassified 80/443 across Q4/Q3/Q2) */
	if (hw.is_truthy(global_sec.web_jhash ?? '1')) {
		push(stmts, '\t\tmeta nfproto ipv4 tcp dport { 80, 443 } counter meta priority set jhash ip saddr . ip daddr . tcp sport . tcp dport mod 3 map { 0 : 0:4, 1 : 0:3, 2 : 0:2 } return comment "airoha-qos:__web_jhash"');
		push(stmts, '\t\tmeta nfproto ipv4 tcp sport { 80, 443 } counter meta priority set jhash ip saddr . ip daddr . tcp sport . tcp dport mod 3 map { 0 : 0:4, 1 : 0:3, 2 : 0:2 } return comment "airoha-qos:__web_jhash"');
		push(stmts, '\t\tmeta nfproto ipv6 tcp dport { 80, 443 } counter meta priority set jhash ip6 saddr . ip6 daddr . tcp sport . tcp dport mod 3 map { 0 : 0:4, 1 : 0:3, 2 : 0:2 } return comment "airoha-qos:__web_jhash"');
		push(stmts, '\t\tmeta nfproto ipv6 tcp sport { 80, 443 } counter meta priority set jhash ip6 saddr . ip6 daddr . tcp sport . tcp dport mod 3 map { 0 : 0:4, 1 : 0:3, 2 : 0:2 } return comment "airoha-qos:__web_jhash"');
	}

	/* 8. Small-Packet Interactive Priority */
	if (hw.is_truthy(global_sec.small_pkt_prio ?? '1')) {
		let sp_bytes = hw.parse_uint(global_sec.small_pkt_bytes ?? '256', 64, 1024) ?? 256;
		let sp_cos = hw.parse_uint(global_sec.small_pkt_cos ?? '6', 0, COS_MAX) ?? 6;
		let sp_mode = (global_sec.small_pkt_mode == 'all') ? 'all' : 'udp_icmp';
		if (sp_mode == 'all') {
			push(stmts, `\t\tmeta l4proto != tcp meta length <= ${sp_bytes} counter meta priority set 0:${sp_cos} return comment "airoha-qos:__small_pkt"`);
			push(stmts, `\t\tmeta l4proto tcp tcp flags & psh != 0 meta length <= ${sp_bytes} counter meta priority set 0:${sp_cos} return comment "airoha-qos:__small_pkt"`);
		} else {
			push(stmts, `\t\tmeta l4proto { icmp, ipv6-icmp, udp } meta length <= ${sp_bytes} counter meta priority set 0:${sp_cos} return comment "airoha-qos:__small_pkt"`);
			push(stmts, `\t\ttcp dport { 22, 53, 853 } meta length <= ${sp_bytes} counter meta priority set 0:${sp_cos} return comment "airoha-qos:__small_pkt"`);
		}
	}

	/* 9. Baseline Default CoS */
	let def_cos = hw.parse_uint(global_sec.default_cos ?? '2', 0, COS_MAX) ?? 2;
	if (def_cos > 0)
		push(stmts, `\t\tcounter meta priority set 0:${def_cos} return comment "airoha-qos:__default"`);

	let body = ['# Managed by luci-app-airoha-qos — do not edit manually'];
	if (!no_dom_nftset) {
		for (let sb in app_plan.sets_nft)
			push(body, replace(sb, 'airoha_qos_app_', 'airoha_qos_app_'));
	}
	push(body, 'chain airoha_qos_mangle {');
	push(body, '\ttype filter hook forward priority mangle + 5; policy accept;');
	push(body, join('\n', stmts));
	push(body, '}');
	push(body, '');

	let dnsmasq_out = '';
	if (!no_dom_nftset) {
		dnsmasq_out = replace(app_plan.dnsmasq_conf || '', 'airoha_qos_app_', 'airoha_qos_app_');
		dnsmasq_out = replace(dnsmasq_out, 'luci-app-airoha-qos', 'luci-app-airoha-qos');
	}

	return {
		content: join('\n', body),
		rule_count: length(stmts),
		warnings,
		dnsmasq_conf: dnsmasq_out,
		active_cos_sets: no_dom_nftset ? [] : app_plan.active_cos_sets,
		app_domain_count: app_plan.domain_count,
		app_port_count: app_plan.port_count
	};
};

export const WAN_MCAST_DROP_CLS_SLOT = 111;

export function parse_fe_cls_wan_mcast_drop(text) {
	if (text == null || text == '')
		return { available: false, active: false, slot_busy: false };
	let active = false;
	let slot_busy = false;
	let slot_tok = `slot=${WAN_MCAST_DROP_CLS_SLOT}`;
	for (let line in split(text, '\n')) {
		if (index(line, 'profile=wan') < 0 || index(line, slot_tok) < 0)
			continue;
		slot_busy = true;
		if (index(line, 'dst=224.0.0.0/4') >= 0 &&
		    index(line, 'proto=17') >= 0 &&
		    index(line, 'action=drop') >= 0)
			active = true;
	}
	return { available: true, active, slot_busy };
};

export function parse_dpi_status(text) {
	if (text == null || text == '')
		return { available: false };
	let out = { available: true };
	for (let line in split(text, '\n')) {
		let m = match(trim(line), /^([a-z0-9_]+)=(-?[0-9]+)$/);
		if (m != null)
			out[m[1]] = +m[2];
	}
	return out;
};

export function parse_dpi_apps(text) {
	let items = [];
	if (text == null || text == '')
		return items;
	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == '')
			continue;
		let f = split(s, '\t');
		if (length(f) < 7)
			continue;
		push(items, {
			slot: +f[0],
			app_id: f[1],
			app_name: f[2],
			cos: +f[3],
			source: f[4],
			hits: +f[5],
			bytes: +f[6],
			audit_grp: length(f) >= 8 ? +f[7] : 0,
			blocked_pkts: length(f) >= 9 ? +f[8] : 0,
			blocked_bytes: length(f) >= 10 ? +f[9] : 0
		});
	}
	sort(items, (a, b) => b.hits != a.hits ? (b.hits - a.hits) : (b.bytes - a.bytes));
	return items;
};

export function parse_dpi_flows(text) {
	let map_by_key = {};
	let items = [];
	if (text == null || text == '')
		return { items, by_key: map_by_key };
	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == '')
			continue;
		let f = split(s, '\t');
		if (length(f) < 16)
			continue;
		let rec = {
			family: +f[0],
			proto: +f[1],
			src: f[2],
			sport: +f[3],
			dst: f[4],
			dport: +f[5],
			cos: +f[6],
			source: f[7],
			app_id: f[8] == '-' ? '' : f[8],
			app_name: f[9] == '-' ? '' : f[9],
			host: f[10] == '-' ? '' : f[10],
			pkts: +f[11],
			bytes: +f[12],
			peak_pps: +f[13],
			flags: hex(substr(f[14], 0, 2) == '0x' ? substr(f[14], 2) : f[14]),
			age_s: +f[15]
		};
		let k = `${rec.family}|${rec.proto}|${rec.src}|${rec.sport}|${rec.dst}|${rec.dport}`;
		map_by_key[k] = rec;
		push(items, rec);
	}
	return { items, by_key: map_by_key };
};

export function parse_conntrack_lines(ct_text, dpi_map, ip_to_mac, limit) {
	let all_flows = [];
	let max_n = limit || 120;
	if (ct_text == null || ct_text == '')
		return all_flows;

	for (let line in split(ct_text, '\n')) {
		if (length(line) < 20)
			continue;
		let parts = split(line, ' ');
		let fam_str = parts[0];
		if (fam_str != 'ipv4' && fam_str != 'ipv6') {
			let s = trim(line);
			if (s == '') continue;
			parts = split(s, /\s+/);
			if (length(parts) < 10) continue;
			fam_str = parts[0];
		}
		let fam = fam_str == 'ipv6' ? 6 : 4;
		let proto_str = null;
		let proto = 0;
		let state = '';
		let src1 = null, dst1 = null, src2 = null, sp1 = 0, dp1 = 0;
		let pkts1 = 0, bytes1 = 0, pkts2 = 0, bytes2 = 0;
		let mark = 0, offloaded = false;
		let seen_src = 0, seen_pkts = 0, seen_bytes = 0, tok_i = 0;

		for (let i = 0; i < length(parts); i++) {
			let tok = parts[i];
			if (tok == '')
				continue;
			tok_i++;
			if (tok_i == 3) {
				proto_str = tok;
				if (proto_str != 'tcp' && proto_str != 'udp')
					break;
				proto = proto_str == 'tcp' ? 6 : 17;
				continue;
			}
			if (tok_i < 6)
				continue;
			let eq = index(tok, '=');
			if (eq < 0) {
				if (tok_i == 6 && proto == 6)
					state = tok;
				else if (tok == '[OFFLOAD]' || tok == '[HW_OFFLOAD]')
					offloaded = true;
				continue;
			}
			let p2 = substr(tok, 0, 2);
			if (p2 == 'sr') {
				if (substr(tok, 0, 4) == 'src=') {
					if (seen_src == 0) src1 = substr(tok, 4);
					else if (seen_src == 1) src2 = substr(tok, 4);
					seen_src++;
				}
			} else if (p2 == 'ds') {
				if (seen_src == 1 && dst1 == null && substr(tok, 0, 4) == 'dst=')
					dst1 = substr(tok, 4);
			} else if (p2 == 'sp') {
				if (seen_src == 1 && sp1 == 0 && substr(tok, 0, 6) == 'sport=')
					sp1 = +substr(tok, 6);
			} else if (p2 == 'dp') {
				if (seen_src == 1 && dp1 == 0 && substr(tok, 0, 6) == 'dport=')
					dp1 = +substr(tok, 6);
			} else if (p2 == 'pa') {
				if (substr(tok, 0, 8) == 'packets=') {
					if (seen_pkts == 0) pkts1 = +substr(tok, 8);
					else if (seen_pkts == 1) pkts2 = +substr(tok, 8);
					seen_pkts++;
				}
			} else if (p2 == 'by') {
				if (substr(tok, 0, 6) == 'bytes=') {
					if (seen_bytes == 0) bytes1 = +substr(tok, 6);
					else if (seen_bytes == 1) bytes2 = +substr(tok, 6);
					seen_bytes++;
				}
			} else if (p2 == 'ma') {
				if (substr(tok, 0, 5) == 'mark=')
					mark = +substr(tok, 5);
			}
		}

		if (proto == 0 || !src1 || !dst1)
			continue;
		if (src1 == '127.0.0.1' || dst1 == '127.0.0.1' || src1 == '::1' || dst1 == '::1')
			continue;

		let k = `${fam}|${proto}|${src1}|${sp1}|${dst1}|${dp1}`;
		let drec = dpi_map ? dpi_map[k] : null;
		let cos_valid = (mark & DPI_MARK_COS_VALID) != 0;
		let cos = cos_valid ? ((mark & DPI_MARK_COS_MASK) >> DPI_MARK_COS_SHIFT) : (drec ? drec.cos : -1);
		let is_manual = (mark & DPI_MARK_MANUAL) != 0 || (drec != null && (drec.flags & 4) != 0);
		let is_bt = (mark & DPI_MARK_BT) != 0 || (drec != null && (drec.flags & 2) != 0);

		/* Skip closed/draining TCP flows unless manually pinned or BT-flagged */
		if ((state == 'TIME_WAIT' || state == 'CLOSE' || state == 'LAST_ACK') && !is_manual && !is_bt)
			continue;

		let client_mac = (ip_to_mac && (ip_to_mac[src1] || ip_to_mac[dst1] || (src2 ? ip_to_mac[src2] : null))) || '';
		let rec = {
			family: fam,
			proto: proto_str,
			proto_num: proto,
			src: src1,
			sport: sp1,
			dst: dst1,
			dport: dp1,
			bytes_total: bytes1 + bytes2,
			pkts_total: pkts1 + pkts2,
			cos,
			offloaded,
			source: drec ? drec.source : (is_manual ? 'manual' : (cos_valid ? 'nft_rule' : 'none'))
		};
		if (is_manual) rec.manual = true;
		if (is_bt) rec.bt = true;
		if (drec && drec.app_id != '') rec.app_id = drec.app_id;
		if (drec && drec.app_name != '') rec.app_name = drec.app_name;
		if (drec && drec.host != '') rec.host = drec.host;
		if (client_mac != '') rec.mac = client_mac;

		push(all_flows, rec);
	}

	sort(all_flows, (a, b) => {
		let sa = (a.manual ? 4 : 0) + (a.host || a.app_name ? 2 : 0) + (a.offloaded ? 1 : 0);
		let sb = (b.manual ? 4 : 0) + (b.host || b.app_name ? 2 : 0) + (b.offloaded ? 1 : 0);
		if (b.bytes_total != a.bytes_total)
			return b.bytes_total - a.bytes_total;
		return sb - sa;
	});

	return length(all_flows) > max_n ? slice(all_flows, 0, max_n) : all_flows;
};

export function parse_autorate_state(text) {
	if (text == null || text == '')
		return { running: false };
	try {
		let obj = json(text);
		if (type(obj) == 'object')
			return obj;
	} catch (e) {}
	return { running: false };
};

/**
 * Parse `nft -j list set inet fw4 <set>` JSON into { total, items: [{ ip, expires }] },
 * sorted by largest remaining TTL (most recently DNS-refreshed first).
 */
export function parse_nft_set_elements(raw_json, limit) {
	let max_n = limit || 50;
	let out = { total: 0, items: [] };
	if (raw_json == null || raw_json == '')
		return out;
	let parsed;
	try { parsed = json(raw_json); } catch (e) { return out; }
	if (type(parsed) != 'object' || type(parsed.nftables) != 'array')
		return out;

	let all = [];
	for (let entry in parsed.nftables) {
		if (type(entry.set) != 'object' || type(entry.set.elem) != 'array')
			continue;
		for (let el in entry.set.elem) {
			if (type(el) == 'string') {
				push(all, { ip: el, expires: null });
			} else if (type(el) == 'object' && type(el.elem) == 'object' && el.elem.val != null) {
				push(all, {
					ip: '' + el.elem.val,
					expires: el.elem.expires != null ? +el.elem.expires : null
				});
			}
		}
	}
	out.total = length(all);
	sort(all, (a, b) => {
		let ea = a.expires != null ? a.expires : -1;
		let eb = b.expires != null ? b.expires : -1;
		if (eb != ea) return eb - ea;
		return a.ip < b.ip ? -1 : (a.ip > b.ip ? 1 : 0);
	});
	out.items = length(all) > max_n ? slice(all, 0, max_n) : all;
	return out;
};

/**
 * Parse `nft list chain inet fw4 airoha_qos_mangle` text into a map:
 *   comment_key -> [ { expr, packets, bytes }, ... ] (sorted by packets desc).
 */
export function parse_nft_mangle_rules_detail(text) {
	let by_key = {};
	if (text == null || text == '')
		return by_key;
	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == '' || index(s, 'comment "airoha-qos:') < 0)
			continue;
		let m = match(s, /^(.*?)\s*counter\s+packets\s+([0-9]+)\s+bytes\s+([0-9]+)\s+.*comment\s+"airoha-qos:([^"]+)"$/);
		if (m == null)
			continue;
		let expr = trim(m[1]);
		expr = trim(replace(expr, /\s*ct mark set\b.*$/, ''));
		if (expr == '')
			expr = '(any)';
		let pkts = +m[2];
		let bytes = +m[3];
		let key = m[4];
		if (!exists(by_key, key))
			by_key[key] = [];
		push(by_key[key], { expr, packets: pkts, bytes });
	}
	for (let k in keys(by_key)) {
		sort(by_key[k], (a, b) => b.packets != a.packets ? (b.packets - a.packets) : (b.bytes - a.bytes));
	}
	return by_key;
};

function domain_matches_suffix(host, dom) {
	if (!host || !dom)
		return false;
	let h = lc(host);
	let d = lc(dom);
	if (h == d)
		return true;
	let hlen = length(h), dlen = length(d);
	if (hlen <= dlen)
		return false;
	return substr(h, hlen - dlen) == d && substr(h, hlen - dlen - 1, 1) == '.';
}

function parse_port_ranges(spec_list) {
	let out = [];
	if (type(spec_list) == 'string') {
		let s = trim(spec_list);
		if (substr(s, 0, 2) == '!=') s = trim(substr(s, 2));
		else if (substr(s, 0, 1) == '!') s = trim(substr(s, 1));
		spec_list = split(s, /[[:space:],;]+/);
	}
	for (let tok in (spec_list || [])) {
		let t = trim('' + tok);
		if (t == '') continue;
		let rm = match(t, /^([0-9]+)-([0-9]+)$/);
		if (rm != null) {
			let lo = +rm[1], hi = +rm[2];
			if (lo >= 1 && hi <= 65535 && lo <= hi)
				push(out, [lo, hi]);
		} else if (match(t, /^[0-9]+$/)) {
			let p = +t;
			if (p >= 1 && p <= 65535)
				push(out, [p, p]);
		}
	}
	return out;
}

function port_in_ranges(port, ranges) {
	if (!port || !length(ranges))
		return false;
	for (let r in ranges) {
		if (port >= r[0] && port <= r[1])
			return true;
	}
	return false;
}

function ip_matches_rule_str(ip_str, rule_ip_str) {
	if (!ip_str || !rule_ip_str)
		return true;
	let ip_l = lc(trim(ip_str));
	let r_l = lc(trim(rule_ip_str));
	let slash = index(r_l, '/');
	if (slash < 0)
		return ip_l == r_l;
	let base = trim(substr(r_l, 0, slash));
	let mask = trim(substr(r_l, slash + 1));
	if (mask == '32' || mask == '128')
		return ip_l == base;
	/* For IPv6 suffix masks like ::1234/::ffff:ffff:ffff:ffff, match suffix token */
	if (index(mask, ':') >= 0 && substr(base, 0, 2) == '::') {
		let suf = substr(base, 2);
		return suf != '' && index(ip_l, suf) >= 0;
	}
	/* Simple IPv4 /24 or /16 prefix check */
	if (mask == '24') {
		let p1 = split(ip_l, '.'), p2 = split(base, '.');
		return length(p1) == 4 && length(p2) == 4 && p1[0] == p2[0] && p1[1] == p2[1] && p1[2] == p2[2];
	}
	if (mask == '16') {
		let p1 = split(ip_l, '.'), p2 = split(base, '.');
		return length(p1) == 4 && length(p2) == 4 && p1[0] == p2[0] && p1[1] == p2[1];
	}
	return ip_l == base;
}

function merge_unified_flows(ct_flows, dpi_flows_obj, ip_to_mac) {
	let merged = [];
	let seen = {};
	let by_key = (dpi_flows_obj && dpi_flows_obj.by_key) || {};

	for (let f in (ct_flows || [])) {
		let k = `${f.family}|${f.proto_num}|${f.src}|${f.sport}|${f.dst}|${f.dport}`;
		seen[k] = true;
		let d = by_key[k];
		push(merged, {
			family: f.family,
			proto: f.proto,
			proto_num: f.proto_num,
			src: f.src,
			sport: f.sport,
			dst: f.dst,
			dport: f.dport,
			mac: f.mac || '',
			cos: f.cos,
			source: f.source || 'none',
			app_id: f.app_id || (d ? d.app_id : ''),
			app_name: f.app_name || (d ? d.app_name : ''),
			host: f.host || (d ? d.host : ''),
			pkts: f.pkts_total || 0,
			bytes: f.bytes_total || 0,
			offloaded: !!f.offloaded,
			active: true,
			age_s: d ? d.age_s : 0,
			bt: !!f.bt,
			manual: !!f.manual
		});
	}

	for (let d in ((dpi_flows_obj && dpi_flows_obj.items) || [])) {
		let k = `${d.family}|${d.proto}|${d.src}|${d.sport}|${d.dst}|${d.dport}`;
		if (exists(seen, k))
			continue;
		if (d.app_id == '' && d.host == '' && d.source == 'none')
			continue;
		seen[k] = true;
		let mac = (ip_to_mac && (ip_to_mac[d.src] || ip_to_mac[d.dst])) || '';
		push(merged, {
			family: d.family,
			proto: d.proto == 17 ? 'udp' : 'tcp',
			proto_num: d.proto,
			src: d.src,
			sport: d.sport,
			dst: d.dst,
			dport: d.dport,
			mac,
			cos: d.cos,
			source: d.source || 'none',
			app_id: d.app_id || '',
			app_name: d.app_name || '',
			host: d.host || '',
			pkts: d.pkts || 0,
			bytes: d.bytes || 0,
			offloaded: false,
			active: false,
			age_s: d.age_s || 0,
			bt: (d.flags & 2) != 0,
			manual: (d.flags & 4) != 0
		});
	}

	return merged;
}

/**
 * Pure drill-down builder for the Rules page ("Active App & Classification Rules").
 *
 * Supported kinds:
 *   - 'app_dom'     : queue domain set (__app_dom_c<cos> + __dpi_q<cos> + DNS IPs + DPI apps)
 *   - 'app_rule'    : UCI app_rule section (category or single app)
 *   - 'oaf'         : OpenAppFilter custom_oaf.cfg engine (oaf_* apps + matched flows)
 *   - 'dpi_dynamic' : Kernel dynamic protections (Anti-BT / Elephant / PPS Guard / Manual)
 *   - 'console'     : UCI console_game section
 *   - 'classify'    : UCI classify section
 */
export function build_rule_hits_detail(req, ctx) {
	let kind = '' + (req.kind || '');
	let id = '' + (req.id || '');
	let req_cos = req.cos != null ? +req.cos : -1;

	let dpi_status = ctx.dpi_status || {};
	let dpi_apps = ctx.dpi_apps || [];
	let nft_by_key = ctx.nft_by_key || {};
	let set_elems = ctx.set_elems || null;
	let catalog = ctx.catalog || { categories: [], apps: [], by_id: {}, by_cat: {} };
	let oaf_parsed = ctx.oaf_parsed || { doms: [], sigs: [], apps: [] };
	let unified = merge_unified_flows(ctx.ct_flows || [], ctx.dpi_flows || { items: [], by_key: {} }, ctx.ip_to_mac || {});

	let dpi_app_by_id = {};
	for (let a in dpi_apps)
		dpi_app_by_id[a.app_id] = a;

	/* Map OAF app_id -> { domains[], sig_count, cos, name } for overlap correlation */
	let oaf_doms_by_app = {};
	let oaf_sigs_by_app = {};
	let oaf_meta_by_id = {};
	for (let oa in (oaf_parsed.apps || []))
		oaf_meta_by_id[oa.id] = oa;
	for (let od in (oaf_parsed.doms || [])) {
		if (!exists(oaf_doms_by_app, od.app_id))
			oaf_doms_by_app[od.app_id] = [];
		push(oaf_doms_by_app[od.app_id], od.domain);
	}
	for (let os in (oaf_parsed.sigs || []))
		oaf_sigs_by_app[os.app_id] = (oaf_sigs_by_app[os.app_id] || 0) + 1;

	let title = id;
	let cos = req_cos;
	let matched_apps = [];
	let catalog_apps = [];
	let matched_flows = [];
	let nft_rules = [];
	let dpi_hits_total = 0;
	let dpi_bytes_total = 0;
	let nft_packets = 0;
	let nft_bytes = 0;
	let apps_total = 0;
	let audit_mib = ctx.audit_mib || null;
	let hw_ul_bytes = 0;
	let hw_dl_bytes = 0;
	let hw_pkts = 0;
	let hw_seen_grps = {};

	let add_hw_grp = (g_idx) => {
		if (!audit_mib || !audit_mib.available || !g_idx || exists(hw_seen_grps, '' + g_idx))
			return;
		let rec = (audit_mib.by_grp || {})['' + g_idx];
		if (!rec)
			return;
		hw_seen_grps['' + g_idx] = true;
		hw_ul_bytes += rec.ul_bytes || 0;
		hw_dl_bytes += rec.dl_bytes || 0;
		hw_pkts += rec.total_pkts || 0;
	};

	let push_nft_key = (k) => {
		for (let r in (nft_by_key[k] || [])) {
			nft_packets += r.packets;
			nft_bytes += r.bytes;
			if (length(nft_rules) < 40)
				push(nft_rules, r);
		}
	};

	let sort_and_cap_flows = (list) => {
		sort(list, (a, b) => {
			if (a.active != b.active) return a.active ? -1 : 1;
			if (b.bytes != a.bytes) return b.bytes - a.bytes;
			return (a.age_s || 0) - (b.age_s || 0);
		});
		return length(list) > 60 ? slice(list, 0, 60) : list;
	};

	if (kind == 'app_dom') {
		let c = parse_uint(id, 0, COS_MAX);
		if (c == null) c = parse_uint('' + req_cos, 0, COS_MAX);
		if (c == null)
			return { ok: false, error: 'invalid queue cos' };
		cos = c;
		title = `Q${c}`;
		push_nft_key('__app_dom_c' + c);
		push_nft_key('__dpi_q' + c);

		let set_ip_map = {};
		if (set_elems) {
			for (let e in (set_elems.v4 || [])) set_ip_map[lc(e.ip)] = 'v4';
			for (let e in (set_elems.v6 || [])) set_ip_map[lc(e.ip)] = 'v6';
		}

		for (let a in dpi_apps) {
			if (a.cos != c) continue;
			if (a.audit_grp > 0)
				add_hw_grp(a.audit_grp);
			let is_oaf = substr(a.app_id, 0, 4) == 'oaf_';
			let is_cat = substr(a.app_id, 0, 4) == 'cat_';
			let raw_id = (is_cat || is_oaf) ? substr(a.app_id, 4) : a.app_id;
			let cap = is_cat ? catalog.by_id[raw_id] : null;
			dpi_hits_total += a.hits;
			dpi_bytes_total += a.bytes;
			push(matched_apps, {
				app_id: a.app_id,
				raw_id,
				app_name: a.app_name || (cap ? cap.name : a.app_id),
				cat: cap ? cap.cat : (is_oaf ? 'oaf' : ''),
				cos: a.cos,
				source: a.source,
				hits: a.hits,
				bytes: a.bytes,
				origin: is_oaf ? 'oaf' : (is_cat ? 'catalog' : 'dpi'),
				domains: cap ? slice(cap.domains || [], 0, 5) : slice(oaf_doms_by_app[a.app_id] || [], 0, 5)
			});
		}
		apps_total = length(matched_apps);

		/* Also mark which cached DNS IPs currently have active connections */
		let active_ip_hits = {};
		for (let f in unified) {
			let d_hit = (f.cos == c && (f.app_id != '' || f.source == 'tls_sni' || f.source == 'http_host' || f.source == 'oaf_bytes' || f.source == 'port_sig'));
			let s_hit = exists(set_ip_map, lc(f.dst)) || exists(set_ip_map, lc(f.src));
			if (!d_hit && !s_hit)
				continue;
			if (exists(set_ip_map, lc(f.dst))) active_ip_hits[lc(f.dst)] = (active_ip_hits[lc(f.dst)] || 0) + 1;
			if (exists(set_ip_map, lc(f.src))) active_ip_hits[lc(f.src)] = (active_ip_hits[lc(f.src)] || 0) + 1;
			let rec = { ...f, match_via: d_hit ? (f.source || 'dpi') : 'dns_set' };
			push(matched_flows, rec);
		}
		if (set_elems) {
			for (let e in (set_elems.v4 || [])) e.flows = active_ip_hits[lc(e.ip)] || 0;
			for (let e in (set_elems.v6 || [])) e.flows = active_ip_hits[lc(e.ip)] || 0;
		}
	} else if (kind == 'app_rule') {
		let sec = ctx.section;
		if (!sec)
			return { ok: false, error: 'app_rule section not found' };
		let sec_key = sec['.name'] || id;
		let mtype = sec.match_type == 'app' ? 'app' : 'category';
		cos = parse_uint(sec.cos ?? '6', 0, COS_MAX) ?? 6;
		push_nft_key('__app_' + sec_key);

		let target_apps = [];
		if (mtype == 'app') {
			let ap = catalog.by_id[sec.app_id || ''];
			title = ap ? ap.name : (sec.app_id || id);
			if (ap) push(target_apps, ap);
			let lbl_rec = audit_mib && audit_mib.by_label ? audit_mib.by_label[sanitize_token('app_' + (sec.app_id || ''), 30)] : null;
			if (lbl_rec) add_hw_grp(lbl_rec.grp);
		} else {
			let cat_id = sec.category || '';
			title = cat_id;
			for (let cobj in (catalog.categories || [])) {
				if (cobj.id == cat_id) { title = cobj.name || cat_id; break; }
			}
			target_apps = catalog.by_cat[cat_id] || [];
			if (AUDIT_CAT_SLOTS[cat_id])
				add_hw_grp(AUDIT_CAT_SLOTS[cat_id]);
		}
		apps_total = length(target_apps);

		/* Build domain & port reverse indexes for this rule's apps */
		let rule_doms = {};
		let rule_app_ids = {};
		let tcp_port_apps = [];
		let udp_port_apps = [];
		let port_flow_hits = {}; /* raw app.id -> active port-matched flow count */

		for (let ap in target_apps) {
			let dpi_id = sanitize_token('cat_' + ap.id, 30);
			rule_app_ids[dpi_id] = ap;
			for (let d in (ap.domains || [])) {
				let nd = hw.normalize_domain(d);
				if (nd != null) rule_doms[nd] = ap;
			}
			let tr = parse_port_ranges(ap.tcp || []);
			if (length(tr)) push(tcp_port_apps, { app: ap, ranges: tr });
			let ur = parse_port_ranges(ap.udp || []);
			if (length(ur)) push(udp_port_apps, { app: ap, ranges: ur });
		}

		/* Check OAF rules whose domains overlap with this rule's catalog domains (OAF takes priority in DPI) */
		let overlap_oaf_ids = {};
		for (let oaid in keys(oaf_doms_by_app)) {
			let od_list = oaf_doms_by_app[oaid];
			let overlapped = false;
			for (let od in od_list) {
				if (exists(rule_doms, od)) { overlapped = true; break; }
				for (let rd in keys(rule_doms)) {
					if (domain_matches_suffix(od, rd) || domain_matches_suffix(rd, od)) {
						overlapped = true;
						break;
					}
				}
				if (overlapped) break;
			}
			if (overlapped)
				overlap_oaf_ids[oaid] = true;
		}

		/* 1. Collect matching live flows (DPI app_id, OAF overlap, SNI domain, or port rule) */
		for (let f in unified) {
			let via = null;
			let port_app_names = [];

			if (f.app_id != '' && exists(rule_app_ids, f.app_id)) {
				via = f.source || 'tls_sni';
			} else if (f.app_id != '' && exists(overlap_oaf_ids, f.app_id)) {
				via = 'oaf_overlap';
			} else if (f.host != '') {
				for (let rd in keys(rule_doms)) {
					if (domain_matches_suffix(f.host, rd)) {
						via = 'sni_dom';
						break;
					}
				}
			}

			if (via == null && f.cos == cos) {
				let plist = f.proto_num == 17 ? udp_port_apps : tcp_port_apps;
				for (let pa in plist) {
					if (port_in_ranges(f.dport, pa.ranges) || port_in_ranges(f.sport, pa.ranges)) {
						via = 'port_rule';
						port_flow_hits[pa.app.id] = (port_flow_hits[pa.app.id] || 0) + 1;
						if (length(port_app_names) < 3)
							push(port_app_names, pa.app.name || pa.app.id);
					}
				}
			}

			if (via != null) {
				let rec = { ...f, match_via: via };
				if (length(port_app_names))
					rec.port_apps = port_app_names;
				push(matched_flows, rec);
			}
		}

		/* 2. Collect per-app DPI hits + port-active apps + full compact catalog list */
		let cat_rows = [];
		for (let ap in target_apps) {
			let dpi_id = sanitize_token('cat_' + ap.id, 30);
			let st = dpi_app_by_id[dpi_id];
			let p_flows = port_flow_hits[ap.id] || 0;
			let hits = st ? st.hits : 0;
			let bytes = st ? st.bytes : 0;
			if (hits > 0 || bytes > 0 || p_flows > 0) {
				dpi_hits_total += hits;
				dpi_bytes_total += bytes;
				push(matched_apps, {
					app_id: dpi_id,
					raw_id: ap.id,
					app_name: ap.name || ap.id,
					cat: ap.cat || '',
					cos: st ? st.cos : cos,
					source: st ? st.source : 'port_rule',
					hits,
					bytes,
					port_flows: p_flows,
					origin: 'catalog',
					domains: slice(ap.domains || [], 0, 5),
					tcp: slice(ap.tcp || [], 0, 4),
					udp: slice(ap.udp || [], 0, 4)
				});
			}
			push(cat_rows, {
				id: ap.id,
				name: ap.name || ap.id,
				hits,
				bytes,
				port_flows: p_flows,
				d_cnt: length(ap.domains || []),
				p_cnt: length(ap.tcp || []) + length(ap.udp || []),
				domains: slice(ap.domains || [], 0, 3)
			});
		}

		/* Include overlapping OAF apps that hit (with clear origin='oaf_overlap' tag) */
		for (let oaid in keys(overlap_oaf_ids)) {
			let st = dpi_app_by_id[oaid];
			if (!st || (st.hits <= 0 && st.bytes <= 0))
				continue;
			dpi_hits_total += st.hits;
			dpi_bytes_total += st.bytes;
			push(matched_apps, {
				app_id: oaid,
				raw_id: substr(oaid, 4),
				app_name: st.app_name || oaid,
				cat: 'oaf',
				cos: st.cos,
				source: st.source,
				hits: st.hits,
				bytes: st.bytes,
				origin: 'oaf_overlap',
				domains: slice(oaf_doms_by_app[oaid] || [], 0, 5)
			});
		}

		sort(matched_apps, (a, b) => {
			if (b.hits != a.hits) return b.hits - a.hits;
			if ((b.port_flows || 0) != (a.port_flows || 0)) return (b.port_flows || 0) - (a.port_flows || 0);
			return b.bytes - a.bytes;
		});
		sort(cat_rows, (a, b) => {
			let sa = a.hits * 1000 + (a.port_flows || 0);
			let sb = b.hits * 1000 + (b.port_flows || 0);
			if (sb != sa) return sb - sa;
			return a.name < b.name ? -1 : (a.name > b.name ? 1 : 0);
		});
		catalog_apps = length(cat_rows) > 140 ? slice(cat_rows, 0, 140) : cat_rows;
	} else if (kind == 'oaf') {
		title = 'OpenAppFilter (feature.cfg)';
		if (audit_mib && audit_mib.groups) {
			for (let g in audit_mib.groups) {
				if (substr(g.label || '', 0, 4) == 'oaf_' || substr(g.label || '', 0, 4) == 'oaf:')
					add_hw_grp(g.grp);
			}
		}
		apps_total = length(oaf_parsed.apps || []);
		let seen_oaf = {};
		for (let oa in (oaf_parsed.apps || [])) {
			seen_oaf[oa.id] = true;
			let st = dpi_app_by_id[oa.id];
			let hits = st ? st.hits : 0;
			let bytes = st ? st.bytes : 0;
			dpi_hits_total += hits;
			dpi_bytes_total += bytes;
			if (hits > 0 || bytes > 0) {
				push(matched_apps, {
					app_id: oa.id,
					raw_id: substr(oa.id, 4),
					app_name: oa.name || oa.id,
					cat: oa.class_name || 'oaf',
					cos: st ? st.cos : oa.cos,
					source: st ? st.source : 'oaf_bytes',
					hits,
					bytes,
					origin: 'oaf',
					domains: slice(oaf_doms_by_app[oa.id] || [], 0, 5),
					sig_cnt: oaf_sigs_by_app[oa.id] || 0
				});
			}
			push(catalog_apps, {
				id: oa.id,
				name: oa.name || oa.id,
				cos: oa.cos,
				hits,
				bytes,
				d_cnt: length(oaf_doms_by_app[oa.id] || []),
				p_cnt: oaf_sigs_by_app[oa.id] || 0,
				domains: slice(oaf_doms_by_app[oa.id] || [], 0, 4)
			});
		}
		for (let a in dpi_apps) {
			if (substr(a.app_id, 0, 4) == 'oaf_' && !exists(seen_oaf, a.app_id)) {
				dpi_hits_total += a.hits;
				dpi_bytes_total += a.bytes;
				push(matched_apps, {
					app_id: a.app_id, raw_id: substr(a.app_id, 4),
					app_name: a.app_name || a.app_id, cat: 'oaf',
					cos: a.cos, source: a.source, hits: a.hits, bytes: a.bytes,
					origin: 'oaf', domains: []
				});
			}
		}
		sort(matched_apps, (a, b) => b.hits != a.hits ? (b.hits - a.hits) : (b.bytes - a.bytes));
		sort(catalog_apps, (a, b) => b.hits != a.hits ? (b.hits - a.hits) : (a.name < b.name ? -1 : 1));

		for (let f in unified) {
			if (substr(f.app_id, 0, 4) == 'oaf_' || f.source == 'oaf_bytes' || f.source == 'port_sig')
				push(matched_flows, { ...f, match_via: f.source || 'oaf' });
		}
	} else if (kind == 'dpi_dynamic') {
		title = 'Dynamic DPI Protection';
		add_hw_grp(AUDIT_SPECIAL_SLOTS.bt_dpi);
		add_hw_grp(AUDIT_SPECIAL_SLOTS.elephant);
		add_hw_grp(AUDIT_SPECIAL_SLOTS.pps_guard);
		add_hw_grp(AUDIT_SPECIAL_SLOTS.manual);
		for (let c = 7; c >= 0; c--)
			push_nft_key('__dpi_q' + c);

		let dyn_defs = [
			{ id: 'bt_dpi', name: 'BitTorrent / WebRTC / UDP P2P', cos: dpi_status.bt_cos ?? 0, source: 'bt_dpi', hits: dpi_status.bt_hits || 0 },
			{ id: 'elephant', name: 'Elephant Flow Auto-Demotion', cos: dpi_status.elephant_cos ?? 1, source: 'elephant', hits: dpi_status.elephant_hits || 0 },
			{ id: 'pps_guard', name: 'Game Queue PPS Guard', cos: dpi_status.pps_guard_cos ?? 2, source: 'pps_guard', hits: dpi_status.pps_guard_hits || 0 },
			{ id: 'manual', name: 'Manual Cockpit Pin', cos: -1, source: 'manual', hits: dpi_status.manual_overrides || 0 }
		];
		apps_total = length(dyn_defs);
		for (let dd in dyn_defs) {
			dpi_hits_total += dd.hits;
			push(matched_apps, {
				app_id: dd.id, raw_id: dd.id, app_name: dd.name,
				cat: 'dynamic', cos: dd.cos, source: dd.source,
				hits: dd.hits, bytes: 0, origin: 'dynamic', domains: []
			});
		}
		for (let f in unified) {
			if (f.bt || f.manual || f.source == 'bt_dpi' || f.source == 'elephant' || f.source == 'pps_guard' || f.source == 'manual')
				push(matched_flows, { ...f, match_via: f.bt ? 'bt_dpi' : (f.manual ? 'manual' : f.source) });
		}
	} else if (kind == 'console') {
		let sec = ctx.section;
		if (!sec)
			return { ok: false, error: 'console_game section not found' };
		let sec_key = sec['.name'] || id;
		cos = parse_uint(sec.cos ?? '6', 0, COS_MAX) ?? 6;
		title = sec.name || sec.ip || sec.mac || id;
		push_nft_key('__console_' + sec_key);

		let excl_str = trim('' + (sec.exclude_ports ?? '!=80,443'));
		let negate = substr(excl_str, 0, 1) == '!';
		let pranges = parse_port_ranges(excl_str);
		let want_mac = sec.mac ? lc(sec.mac) : '';
		let want_ip = sec.ip || '';

		for (let f in unified) {
			if (f.proto_num != 17) continue;
			let host_ok = false;
			if (want_ip != '' && (ip_matches_rule_str(f.src, want_ip) || ip_matches_rule_str(f.dst, want_ip)))
				host_ok = true;
			if (want_mac != '' && f.mac != '' && lc(f.mac) == want_mac)
				host_ok = true;
			if (!host_ok) continue;
			if (length(pranges)) {
				let in_p = port_in_ranges(f.dport, pranges) || port_in_ranges(f.sport, pranges);
				if (negate ? in_p : !in_p) continue;
			}
			push(matched_flows, { ...f, match_via: 'nft_rule' });
		}
	} else if (kind == 'classify') {
		let sec = ctx.section;
		if (!sec)
			return { ok: false, error: 'classify section not found' };
		let sec_key = sec['.name'] || id;
		cos = parse_uint(sec.cos ?? '6', 0, COS_MAX) ?? 6;
		title = sec.name || id;
		push_nft_key(sec_key);

		let proto = lc(sec.proto || 'any');
		let dp_raw = trim('' + (sec.dst_port ?? ''));
		let dp_neg = substr(dp_raw, 0, 1) == '!';
		let dp_ranges = parse_port_ranges(dp_raw);
		let sp_raw = trim('' + (sec.src_port ?? ''));
		let sp_neg = substr(sp_raw, 0, 1) == '!';
		let sp_ranges = parse_port_ranges(sp_raw);
		let want_mac = sec.src_mac ? lc(sec.src_mac) : '';

		for (let f in unified) {
			if (proto == 'tcp' && f.proto_num != 6) continue;
			if (proto == 'udp' && f.proto_num != 17) continue;
			if (proto == 'icmp') continue;
			if (sec.src_ip && !ip_matches_rule_str(f.src, sec.src_ip) && !ip_matches_rule_str(f.dst, sec.src_ip))
				continue;
			if (sec.dst_ip && !ip_matches_rule_str(f.dst, sec.dst_ip) && !ip_matches_rule_str(f.src, sec.dst_ip))
				continue;
			if (want_mac != '' && lc(f.mac || '') != want_mac)
				continue;
			if (length(dp_ranges)) {
				let hit = port_in_ranges(f.dport, dp_ranges) || port_in_ranges(f.sport, dp_ranges);
				if (dp_neg ? hit : !hit) continue;
			}
			if (length(sp_ranges)) {
				let hit = port_in_ranges(f.sport, sp_ranges) || port_in_ranges(f.dport, sp_ranges);
				if (sp_neg ? hit : !hit) continue;
			}
			push(matched_flows, { ...f, match_via: 'nft_rule' });
		}
	} else {
		return { ok: false, error: 'unknown drill-down kind: ' + kind };
	}

	let flows_total = length(matched_flows);
	matched_flows = sort_and_cap_flows(matched_flows);
	let dpi_apps_hit = 0;
	for (let ma in matched_apps) {
		if ((ma.hits || 0) > 0 || (ma.port_flows || 0) > 0)
			dpi_apps_hit++;
	}
	if (length(matched_apps) > 80)
		matched_apps = slice(matched_apps, 0, 80);

	return {
		ok: true,
		kind,
		id,
		title,
		cos,
		summary: {
			dpi_hits: dpi_hits_total,
			dpi_bytes: dpi_bytes_total,
			dpi_apps_hit,
			dpi_apps_total: apps_total,
			nft_packets,
			nft_bytes,
			hw_available: !!(audit_mib && audit_mib.available && audit_mib.enabled),
			hw_ul_bytes,
			hw_dl_bytes,
			hw_total_bytes: hw_ul_bytes + hw_dl_bytes,
			hw_pkts,
			set_v4_total: set_elems ? (set_elems.v4_total || 0) : 0,
			set_v6_total: set_elems ? (set_elems.v6_total || 0) : 0,
			flows_total,
			subrules_count: length(nft_rules)
		},
		matched_apps,
		catalog_apps,
		flows: matched_flows,
		nft_rules,
		set_elems
	};
};

/**
 * Parse legacy audit group MIB table (fallback when /proc/airoha_dpi/group_stats is absent).
 */
export function parse_audit_mib(text) {
	if (text == null || text == '')
		return {
			available: false, enabled: false, rate_limited: 0, rate_limited_groups: 0,
			groups: [], by_grp: {}, by_label: {},
			total_ul_bytes: 0, total_dl_bytes: 0, total_bytes: 0, total_pkts: 0, total_drop_pkts: 0
		};

	let out = {
		available: true,
		enabled: false,
		group64: false,
		policer_ready: false,
		pm_ready: false,
		pol2_cfg: false,
		pol1_dummy: false,
		rate_limited: 0,
		rate_limited_groups: 0,
		groups: [],
		by_grp: {},
		by_label: {},
		total_ul_bytes: 0,
		total_dl_bytes: 0,
		total_bytes: 0,
		total_pkts: 0,
		total_drop_pkts: 0
	};

	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == '')
			continue;
		if (substr(s, 0, 14) == 'audit_enabled=') {
			for (let tok in split(s, /\s+/)) {
				let kv = split(tok, '=');
				if (length(kv) != 2) continue;
				if (kv[0] == 'audit_enabled') out.enabled = (kv[1] == '1');
				else if (kv[0] == 'group64') out.group64 = (kv[1] == '1');
				else if (kv[0] == 'policer_ready') out.policer_ready = (kv[1] == '1');
				else if (kv[0] == 'pm_ready') out.pm_ready = (kv[1] == '1');
				else if (kv[0] == 'pol2_cfg') out.pol2_cfg = (kv[1] == '1');
				else if (kv[0] == 'pol1_dummy') out.pol1_dummy = (kv[1] == '1');
				else if (kv[0] == 'rate_limited') out.rate_limited = +kv[1];
			}
			continue;
		}
		if (substr(s, 0, 4) != 'grp=')
			continue;
		let rec = {
			grp: 0, pol2_ul: 0, pol2_dl: 0,
			ul_pkts: 0, ul_bytes: 0, dl_pkts: 0, dl_bytes: 0,
			ul_kbps: 0, dl_kbps: 0, ul_drop: 0, dl_drop: 0,
			label: ''
		};
		for (let tok in split(s, /\s+/)) {
			let eq = index(tok, '=');
			if (eq <= 0) continue;
			let k = substr(tok, 0, eq);
			let v = substr(tok, eq + 1);
			if (k == 'grp') rec.grp = +v;
			else if (k == 'pol2_ul') rec.pol2_ul = +v;
			else if (k == 'pol2_dl') rec.pol2_dl = +v;
			else if (k == 'ul_pkts') rec.ul_pkts = +v;
			else if (k == 'ul_bytes') rec.ul_bytes = +v;
			else if (k == 'dl_pkts') rec.dl_pkts = +v;
			else if (k == 'dl_bytes') rec.dl_bytes = +v;
			else if (k == 'ul_kbps') rec.ul_kbps = +v;
			else if (k == 'dl_kbps') rec.dl_kbps = +v;
			else if (k == 'ul_drop') rec.ul_drop = +v;
			else if (k == 'dl_drop') rec.dl_drop = +v;
			else if (k == 'label') rec.label = (v == '-' ? '' : v);
		}
		if (rec.grp <= 0)
			continue;
		rec.total_bytes = rec.ul_bytes + rec.dl_bytes;
		rec.total_pkts = rec.ul_pkts + rec.dl_pkts;
		rec.drop_pkts = rec.ul_drop + rec.dl_drop;
		out.total_ul_bytes += rec.ul_bytes;
		out.total_dl_bytes += rec.dl_bytes;
		out.total_bytes += rec.total_bytes;
		out.total_pkts += rec.total_pkts;
		out.total_drop_pkts += rec.drop_pkts;
		if (rec.ul_kbps > 0 || rec.dl_kbps > 0)
			out.rate_limited_groups++;
		push(out.groups, rec);
		out.by_grp['' + rec.grp] = rec;
		if (rec.label != '')
			out.by_label[rec.label] = rec;
	}
	if (out.rate_limited == 0 && out.rate_limited_groups > 0)
		out.rate_limited = out.rate_limited_groups;
	sort(out.groups, (a, b) => b.total_bytes != a.total_bytes ? (b.total_bytes - a.total_bytes) : (a.grp - b.grp));
	return out;
};

/**
 * Parse /proc/airoha_dpi/audit_log (newest-first tab-separated kernel ring).
 */
export function parse_audit_log(text, limit) {
	let items = [];
	let max_n = limit || 4096;
	if (text == null || text == '')
		return items;

	for (let line in split(text, '\n')) {
		if (length(items) >= max_n)
			break;
		let s = trim(line);
		if (s == '')
			continue;
		let item = parse_audit_line(s);
		if (item)
			push(items, item);
	}
	return items;
};

/**
 * Filter & paginate kernel audit events while keeping ubus responses well under 48 KB.
 */
export function filter_audit_events(events, opts) {
	opts = opts || {};
	let q = lc(trim('' + (opts.q ?? '')));
	let dev = lc(trim('' + (opts.device ?? '')));
	let grp = opts.grp != null ? +opts.grp : 0;
	let src_f = trim('' + (opts.source ?? ''));
	let since_ts = opts.since_ts != null ? +opts.since_ts : 0;
	let until_ts = opts.until_ts != null ? +opts.until_ts : 0;
	let lim = parse_uint(opts.limit ?? '150', 10, 250) ?? 150;
	let off = parse_uint(opts.offset ?? '0', 0, 262144) ?? 0;
	let ip_to_mac = opts.ip_to_mac || null;
	let dev_names = opts.dev_names || null;

	let need_emac = (dev != '' || q != '');
	let matched = [];
	for (let e in (events || [])) {
		if (since_ts > 0 && e.ts < since_ts)
			continue;
		if (until_ts > 0 && e.ts > until_ts)
			continue;
		if (grp > 0 && e.audit_grp != grp)
			continue;
		if (src_f != '' && e.source != src_f)
			continue;
		if (need_emac) {
			let emac = lc(e.mac || (ip_to_mac && (ip_to_mac[e.src] || ip_to_mac[lc(e.src || '')] || ip_to_mac[e.dst] || ip_to_mac[lc(e.dst || '')])) || '');
			if (dev != '') {
				if (emac != dev && lc(e.src || '') != dev)
					continue;
			}
			if (q != '') {
				let drec = dev_names && ((emac != '' && dev_names[emac]) || (e.src != '' && dev_names[e.src]));
				let dname = drec ? (drec.name || '') : '';
				let hay = lc(`${e.src} ${e.dst} ${emac} ${dname} ${e.host} ${e.app_name} ${e.app_id} ${e.source} ${e.dport}`);
				if (index(hay, q) < 0)
					continue;
			}
		}
		push(matched, e);
	}
	let total = length(matched);
	let page = off < total ? slice(matched, off, off + lim) : [];
	let out = { total, items: page };
	if (opts.include_matched)
		out.matched = matched;
	return out;
};

export const DEVICE_DOMAIN_FINGERPRINTS = [
	/* Smart Home / IoT / Appliances (high specificity first) */
	{ pat: 'narwaltech.com', name: 'Narwal Vacuum', prio: 100 },
	{ pat: 'roborock.com', name: 'Roborock Vacuum', prio: 100 },
	{ pat: 'ecovacs.com', name: 'Ecovacs Vacuum', prio: 100 },
	{ pat: 'ecovacs.cn', name: 'Ecovacs Vacuum', prio: 100 },
	{ pat: 'dreame.tech', name: 'Dreame Vacuum', prio: 100 },
	{ pat: 'mina.mi.com', name: 'XiaoAi Speaker', prio: 95 },
	{ pat: 'xiaomixiaoai.com', name: 'XiaoAi Device', prio: 92 },
	{ pat: 'miwifi.com', name: 'Xiaomi Router/AP', prio: 92 },
	{ pat: 'tv.mi.com', name: 'Xiaomi TV', prio: 95 },
	{ pat: 'mitv.com', name: 'Xiaomi TV', prio: 95 },
	{ pat: 'miot-spec.org', name: 'Mi Home IoT', prio: 88 },
	{ pat: 'smarthome.iot.mi.com', name: 'Mi Home IoT', prio: 88 },
	{ pat: 'io.mi.com', name: 'Mi Home IoT', prio: 88 },
	{ pat: 'api.mi-img.com', name: 'Mi Home IoT', prio: 84 },
	{ pat: 'aqara.com', name: 'Aqara Smart Home', prio: 92 },
	{ pat: 'lumiunited.com', name: 'Aqara Smart Home', prio: 92 },
	{ pat: 'yeelight.com', name: 'Yeelight Lamp', prio: 92 },
	{ pat: 'tuyacn.com', name: 'Tuya Smart IoT', prio: 90 },
	{ pat: 'tuyaus.com', name: 'Tuya Smart IoT', prio: 90 },
	{ pat: 'ezvizlife.com', name: 'EZVIZ Camera', prio: 94 },
	{ pat: 'ys7.com', name: 'EZVIZ Camera', prio: 94 },
	{ pat: 'tplinkcloud.com', name: 'TP-Link Device', prio: 90 },
	{ pat: 'haier.net', name: 'Haier Appliance', prio: 90 },
	{ pat: 'msmartlife.com', name: 'Midea Appliance', prio: 90 },
	{ pat: 'gree.com', name: 'Gree Appliance', prio: 90 },
	/* NAS / Homelab / Game Consoles */
	{ pat: 'ugnas.com', name: 'UGREEN NAS', prio: 98 },
	{ pat: 'synology.com', name: 'Synology NAS', prio: 98 },
	{ pat: 'quickconnect.to', name: 'Synology NAS', prio: 98 },
	{ pat: 'myqnapcloud.com', name: 'QNAP NAS', prio: 98 },
	{ pat: 'fnnas.com', name: 'fnOS NAS', prio: 98 },
	{ pat: 'fnos.net', name: 'fnOS NAS', prio: 98 },
	{ pat: 'zspace.cn', name: 'ZSpace NAS', prio: 98 },
	{ pat: 'playstation.net', name: 'PlayStation Console', prio: 96 },
	{ pat: 'nintendo.net', name: 'Nintendo Switch', prio: 96 },
	{ pat: 'xboxlive.com', name: 'Xbox Console', prio: 96 },
	/* Mobile Phones / Tablets / Desktop OS */
	{ pat: 'vivo.com.cn', name: 'vivo Phone', prio: 82 },
	{ pat: 'vivoglobal.com', name: 'vivo Phone', prio: 82 },
	{ pat: 'heytapmobi.com', name: 'OPPO/OnePlus Phone', prio: 82 },
	{ pat: 'oppomobile.com', name: 'OPPO/OnePlus Phone', prio: 82 },
	{ pat: 'coloros.com', name: 'OPPO/OnePlus Phone', prio: 82 },
	{ pat: 'hicloud.com', name: 'Huawei Device', prio: 82 },
	{ pat: 'dbankcloud.cn', name: 'Huawei Device', prio: 82 },
	{ pat: 'hihonorcloud.com', name: 'Honor Device', prio: 82 },
	{ pat: 'samsungcloud.com', name: 'Samsung Device', prio: 82 },
	{ pat: 'xiaomi.com', name: 'Xiaomi Device', prio: 72 },
	{ pat: 'miui.com', name: 'Xiaomi Phone', prio: 80 },
	{ pat: 'icloud.com.cn', name: 'Apple Device', prio: 78 },
	{ pat: 'icloud.com', name: 'Apple Device', prio: 78 },
	{ pat: 'push.apple.com', name: 'Apple Device', prio: 78 },
	{ pat: 'activity.windows.com', name: 'Windows PC', prio: 76 },
	{ pat: 'windowsupdate.com', name: 'Windows PC', prio: 76 },
	{ pat: 'msftconnecttest.com', name: 'Windows PC', prio: 74 }
];

const DEVICE_FP_BY_DOMAIN = {};
for (let fp in DEVICE_DOMAIN_FINGERPRINTS) {
	let pat = lc(fp.pat);
	if (!exists(DEVICE_FP_BY_DOMAIN, pat) || fp.prio > DEVICE_FP_BY_DOMAIN[pat].prio)
		DEVICE_FP_BY_DOMAIN[pat] = fp;
}

export const MAC_OUI_VENDORS = {
	'b4:96:91': 'Intel Host',
	'6c:1f:f7': 'UGREEN Device',
	'80:9d:65': 'Narwal Smart Device',
	'54:ef:44': 'Aqara Smart Home',
	'8c:d0:b2': 'Xiaomi Device',
	'78:df:72': 'Xiaomi Device',
	'4c:c6:4c': 'Xiaomi Device',
	'90:fb:5d': 'Xiaomi Device',
	'd4:f0:ea': 'Xiaomi Device',
	'64:cc:2e': 'Xiaomi Device',
	'7c:49:eb': 'Xiaomi Device',
	'34:ce:00': 'Xiaomi Device',
	'3c:3b:ad': 'TP-Link Device',
	'b8:50:d8': 'Smart IoT Device',
	'28:6c:07': 'Xiaomi Device',
	'00:11:32': 'Synology NAS',
	'24:5e:be': 'QNAP NAS',
	'dc:a6:32': 'Raspberry Pi',
	'b8:27:eb': 'Raspberry Pi',
	'e4:5f:01': 'Raspberry Pi',
	'a4:c3:f0': 'Intel Host',
	'f8:e4:3b': 'ASIX USB NIC',
	'00:e0:4c': 'Realtek Host',
	'4c:ed:fb': 'ASUS Device',
	'ac:9e:17': 'ASUS Device',
	'f0:18:98': 'Apple Device',
	'a4:83:e7': 'Apple Device',
	'3c:22:fb': 'Apple Device',
	'bc:d0:74': 'Apple Device',
	'c8:5c:cc': 'Smart Client',
	'cc:4d:75': 'Smart Client'
};

function short_ip_suffix(ip) {
	if (!ip || index(ip, '.') < 0)
		return '';
	let p = split(ip, '.');
	return length(p) == 4 ? ('.' + p[3]) : '';
}

function is_ipv4_str(ip) {
	return ip != null && index(ip, '.') > 0 && index(ip, ':') < 0;
}

function is_lan_ipv4(ip) {
	if (!is_ipv4_str(ip))
		return false;
	if (substr(ip, 0, 8) == '192.168.' || substr(ip, 0, 3) == '10.' || substr(ip, 0, 8) == '169.254.')
		return true;
	if (substr(ip, 0, 4) == '172.') {
		let d2 = index(ip, '.', 4);
		if (d2 > 4) {
			let b = +substr(ip, 4, d2 - 4);
			if (b >= 16 && b <= 31)
				return true;
		}
	}
	return false;
}

function is_lan_ipv6_local(ip) {
	if (!ip || index(ip, ':') < 0)
		return false;
	let s = lc(trim(ip));
	let p2 = substr(s, 0, 2);
	return p2 == 'fc' || p2 == 'fd' || substr(s, 0, 4) == 'fe80';
}

/*
 * Attribute an audit event to its LAN device (MAC + LAN IP).
 * Rejects unmapped external/public WAN peer IPs (e.g. legacy inbound FullCone
 * or WAN scan events with empty MAC) so they never appear as fake LAN devices.
 * Accepts an optional per-call cache map keyed by (mac, src[, matched_dst]) to
 * collapse O(N_events) string/IP checks into O(N_unique_devices).
 */
function resolve_audit_event_device(e, ip_to_mac, dev_cache) {
	if (!e)
		return null;
	let ckey = null;
	if (dev_cache != null) {
		let rsrc = e.src || '';
		let rdst = e.dst || '';
		let rmac = e.mac || '';
		let dst_hit = (ip_to_mac != null && rdst != '' && (exists(ip_to_mac, rdst) || (index(rdst, ':') >= 0 && exists(ip_to_mac, lc(rdst)))));
		ckey = dst_hit ? `${rmac}|${rsrc}|${rdst}` : `${rmac}|${rsrc}`;
		if (exists(dev_cache, ckey))
			return dev_cache[ckey];
	}
	let src = trim('' + (e.src ?? ''));
	let dst = trim('' + (e.dst ?? ''));
	let src_mac = (ip_to_mac && src != '' && (ip_to_mac[src] || ip_to_mac[lc(src)])) || '';
	let dst_mac = (ip_to_mac && dst != '' && (ip_to_mac[dst] || ip_to_mac[lc(dst)])) || '';
	let mac = lc(trim('' + (e.mac ?? '')));
	if (mac == '')
		mac = lc(src_mac || dst_mac || '');

	let src_is_lan = src_mac != '' || is_lan_ipv4(src) || is_lan_ipv6_local(src);
	/* Only trust dst as the LAN endpoint when it matches a known LAN neighbor/DHCP IP
	 * (prevents ISP private 10.x WAN IPs on inbound DNAT events from becoming fake LAN devices). */
	let dst_is_lan = dst_mac != '';

	/* Without a LAN MAC, refuse to materialize an unmapped public WAN IP as a LAN device. */
	if (mac == '' && !src_is_lan && !dst_is_lan) {
		if (ckey != null) dev_cache[ckey] = null;
		return null;
	}

	let lan_ip = '';
	let lan_ipv4 = '';
	if (src_is_lan) {
		lan_ip = src;
		if (is_ipv4_str(src)) lan_ipv4 = src;
	} else if (dst_is_lan) {
		lan_ip = dst;
		if (is_ipv4_str(dst)) lan_ipv4 = dst;
	} else if (mac != '' && src != '' && !is_ipv4_str(src)) {
		/* Global IPv6 LAN client whose NDP entry aged out, still identified by LAN MAC. */
		lan_ip = src;
	}

	let key = mac != '' ? mac : (lan_ip != '' ? lan_ip : 'unknown');
	if (key == 'unknown') {
		if (ckey != null) dev_cache[ckey] = null;
		return null;
	}
	let res = { key, mac, ip: lan_ip, ipv4: lan_ipv4, src_safe: (src_is_lan && (mac != '' || src_mac != '')) };
	if (ckey != null)
		dev_cache[ckey] = res;
	return res;
}

function is_bare_addr_label(s) {
	if (!s || s == '')
		return true;
	let t = lc(trim(s));
	if (t == '' || t == '*' || t == '-')
		return true;
	if (match(t, /^([0-9]{1,3}\.){3}[0-9]{1,3}$/) != null)
		return true;
	if (match(t, /^([0-9a-f]{2}[:-]){5}[0-9a-f]{2}$/) != null)
		return true;
	if (index(t, ':') >= 0 && match(t, /^[0-9a-f:]+$/) != null)
		return true;
	return false;
}

/**
 * Resolve the best human-readable name for a LAN device using 5-tier priority:
 *   1. User custom alias (audit_device / HostPol / Console UCI)
 *   2. Router DHCP / static lease / hosts hostname
 *   3. Observed SNI/HTTP domain behavior fingerprint
 *   4. MAC OUI vendor / randomized-MAC hint
 *   5. Clean IPv4 fallback
 */
export function resolve_device_identity(mac, ip, hosts_counts, known) {
	let m = mac ? lc(trim(mac)) : '';
	let known_v4 = (known && known.mac_to_ipv4 && m != '' && known.mac_to_ipv4[m]) ? known.mac_to_ipv4[m] : '';
	let ipv4 = known_v4 != '' ? known_v4 : (is_ipv4_str(ip) ? ip : '');

	let disp_ip = ipv4 != '' ? ipv4 : (ip || '');
	let suf = short_ip_suffix(ipv4);

	/* Tier 1: Custom Alias (ignore auto-populated bare IP/MAC strings) */
	if (known && known.aliases) {
		let al = (m != '' && known.aliases[m]) ||
			(ipv4 != '' && known.aliases[ipv4]) ||
			(disp_ip != '' && known.aliases[disp_ip]);
		if (al && !is_bare_addr_label(al))
			return { name: trim(al), label: '', suffix: '', source: 'alias', ipv4, ip: disp_ip };
	}

	/* Tier 2: DHCP / Static Lease / Hosts */
	if (known && known.dhcp_names) {
		let dn = (m != '' && known.dhcp_names[m]) ||
			(ipv4 != '' && known.dhcp_names[ipv4]) ||
			(disp_ip != '' && known.dhcp_names[disp_ip]);
		if (dn && !is_bare_addr_label(dn))
			return { name: trim(dn), label: '', suffix: '', source: 'dhcp', ipv4, ip: disp_ip };
	}

	/* Tier 3: Behavior Domain Fingerprint (O(dot-labels) hash lookup instead of O(hosts * patterns)) */
	if (hosts_counts && type(hosts_counts) == 'object') {
		let best_name = '', best_score = 0;
		for (let h in keys(hosts_counts)) {
			let hl = lc(h);
			let matched_fp = null;
			let pos = 0;
			let hlen = length(hl);
			while (pos >= 0 && pos < hlen) {
				let sub = pos == 0 ? hl : substr(hl, pos);
				if (exists(DEVICE_FP_BY_DOMAIN, sub)) {
					let cand = DEVICE_FP_BY_DOMAIN[sub];
					if (!matched_fp || cand.prio > matched_fp.prio)
						matched_fp = cand;
				}
				let dot = index(hl, '.', pos);
				if (dot < 0)
					break;
				pos = dot + 1;
			}
			if (matched_fp) {
				let cnt = +(hosts_counts[h] || 1);
				let bonus = cnt < 50 ? cnt : 50;
				let score = matched_fp.prio * 100 + bonus;
				if (score > best_score) {
					best_score = score;
					best_name = matched_fp.name;
				}
			}
		}
		if (best_name != '')
			return {
				name: suf != '' ? `${best_name} (${suf})` : best_name,
				label: best_name,
				suffix: suf,
				source: 'fingerprint',
				ipv4,
				ip: disp_ip
			};
	}

	/* Tier 4: MAC OUI Vendor */
	if (m != '' && length(m) >= 8) {
		let oui = substr(m, 0, 8);
		if (exists(MAC_OUI_VENDORS, oui)) {
			let vn = MAC_OUI_VENDORS[oui];
			return {
				name: suf != '' ? `${vn} (${suf})` : vn,
				label: vn,
				suffix: suf,
				source: 'oui',
				ipv4,
				ip: disp_ip
			};
		}
		let b0 = hex(substr(m, 0, 2));
		if ((b0 & 0x02) != 0 && suf != '')
			return {
				name: `Mobile Device (${suf})`,
				label: 'Mobile Device',
				suffix: suf,
				source: 'oui',
				ipv4,
				ip: disp_ip
			};
	}

	/* Tier 5: IP fallback */
	return { name: disp_ip || m || 'unknown', label: '', suffix: '', source: 'ip', ipv4, ip: disp_ip };
};

/**
 * Aggregate per-LAN-device behavior profiles from audit events + HostPol /
 * QDMA 64-bit HW ACNT_G2 hardware counters.
 * Note: in host_limits, tx_bytes = host upload (UL), rx_bytes = host download (DL).
 */
export function build_audit_device_profiles(events, hostpol_items, ip_to_mac, known_names, hw_hosts_by_mac) {
	let by_dev = {};
	let hp_by_mac = {};
	for (let h in (hostpol_items || [])) {
		if (h && h.mac)
			hp_by_mac[lc(h.mac)] = h;
	}

	let dev_cache = {};
	for (let e in (events || [])) {
		let ed = resolve_audit_event_device(e, ip_to_mac, dev_cache);
		if (!ed)
			continue;
		let mac = ed.mac;
		let key = ed.key;
		if (!exists(by_dev, key)) {
			by_dev[key] = {
				key,
				mac,
				ip: ed.ip,
				ipv4: ed.ipv4,
				events: 0,
				last_ts: 0,
				apps: {},
				hosts: {},
				grps: {}
			};
		}
		let d = by_dev[key];
		d.events++;
		if (e.ts > d.last_ts) d.last_ts = e.ts;
		if (d.ipv4 == '' && ed.ipv4 != '') d.ipv4 = ed.ipv4;
		if (d.ip == '' && ed.ip != '') d.ip = ed.ip;
		if (e.app_name != '')
			d.apps[e.app_name] = (d.apps[e.app_name] || 0) + 1;
		if (e.host != '')
			d.hosts[e.host] = (d.hosts[e.host] || 0) + 1;
		if (e.audit_grp > 0)
			d.grps['' + e.audit_grp] = (d.grps['' + e.audit_grp] || 0) + 1;
	}

	/* Ensure monitored HostPol devices also appear even with 0 recent events */
	for (let mac in keys(hp_by_mac)) {
		if (!exists(by_dev, mac)) {
			by_dev[mac] = {
				key: mac,
				mac,
				ip: '',
				ipv4: '',
				events: 0,
				last_ts: 0,
				apps: {},
				hosts: {},
				grps: {}
			};
		}
	}

	/* Ensure active QDMA HW accounting devices also appear even if audit events rolled out */
	if (hw_hosts_by_mac) {
		for (let raw_mac in keys(hw_hosts_by_mac)) {
			let hh = hw_hosts_by_mac[raw_mac];
			if (!hh || ((hh.ul_bytes || 0) + (hh.dl_bytes || 0)) <= 0)
				continue;
			let mac = lc(hh.mac || raw_mac);
			if (mac != '' && !exists(by_dev, mac)) {
				by_dev[mac] = {
					key: mac,
					mac,
					ip: '',
					ipv4: '',
					events: 0,
					last_ts: 0,
					apps: {},
					hosts: {},
					grps: {}
				};
			}
		}
	}

	let top_n = (m, n) => {
		let arr = [];
		for (let k in keys(m))
			push(arr, { name: k, count: m[k] });
		sort(arr, (a, b) => b.count != a.count ? (b.count - a.count) : (a.name < b.name ? -1 : 1));
		return length(arr) > n ? slice(arr, 0, n) : arr;
	};

	let list = [];
	for (let k in keys(by_dev)) {
		let d = by_dev[k];
		let hp = d.mac != '' ? hp_by_mac[d.mac] : null;
		let hh = (d.mac != '' && hw_hosts_by_mac) ? hw_hosts_by_mac[d.mac] : null;
		let hw_monitored = (hh != null || hp != null);
		let hw_acnt = hh != null ? !!hh.hw_acnt : false;
		let host_limited = (hp != null);
		let hw_ul_bytes = 0;
		let hw_dl_bytes = 0;
		if (hh != null) {
			hw_ul_bytes = hh.ul_bytes || 0;
			hw_dl_bytes = hh.dl_bytes || 0;
			if (hp != null) {
				if ((hp.tx_bytes || 0) > hw_ul_bytes)
					hw_ul_bytes = hp.tx_bytes || 0;
				if ((hp.rx_bytes || 0) > hw_dl_bytes)
					hw_dl_bytes = hp.rx_bytes || 0;
			}
		} else if (hp != null) {
			hw_ul_bytes = hp.tx_bytes || 0;
			hw_dl_bytes = hp.rx_bytes || 0;
		}
		let ident = resolve_device_identity(d.mac, d.ipv4 || d.ip, d.hosts, known_names);
		push(list, {
			key: d.key,
			mac: d.mac,
			ip: ident.ip || d.ip,
			ipv4: ident.ipv4,
			display_name: ident.name,
			name_label: ident.label,
			name_suffix: ident.suffix,
			name_source: ident.source,
			events: d.events,
			last_ts: d.last_ts,
			hw_monitored,
			hw_acnt,
			host_limited,
			hw_ul_bytes,
			hw_dl_bytes,
			top_apps: top_n(d.apps, 5),
			top_hosts: top_n(d.hosts, 5)
		});
	}
	sort(list, (a, b) => {
		if (b.events != a.events) return b.events - a.events;
		return (b.hw_ul_bytes + b.hw_dl_bytes) - (a.hw_ul_bytes + a.hw_dl_bytes);
	});
	return length(list) > 64 ? slice(list, 0, 64) : list;
};

/**
 * Aggregate a (possibly filtered) set of audit events by LAN device for the
 * device-grouped audit log overview with 1-click drill-down.
 * Note: in host_limits, tx_bytes = host upload (UL), rx_bytes = host download (DL).
 */
export function build_audit_log_device_groups(events, ip_to_mac, known_names, hostpol_items, hw_hosts_by_mac) {
	let by_dev = {};
	let hp_by_mac = {};
	for (let h in (hostpol_items || [])) {
		if (h && h.mac)
			hp_by_mac[lc(h.mac)] = h;
	}

	let dev_cache = {};
	let fast_lan = {};
	for (let e in (events || [])) {
		let fk = (e.mac || '') + '|' + (e.src || '');
		let ed = fast_lan[fk];
		if (!ed) {
			ed = resolve_audit_event_device(e, ip_to_mac, dev_cache);
			if (!ed)
				continue;
			if (ed.src_safe)
				fast_lan[fk] = ed;
		}
		let key = ed.key;
		let d = by_dev[key];
		if (!d) {
			d = by_dev[key] = {
				key,
				mac: ed.mac,
				ip: ed.ip,
				ipv4: ed.ipv4,
				events: 0,
				bytes: 0,
				last_ts: 0,
				first_ts: 0,
				apps: {},
				hosts: {},
				sources: {},
				latest: null
			};
		}
		let ts = +(e.ts || 0);
		d.events++;
		d.bytes += +(e.bytes || 0);
		if (ts > 0) {
			if (d.last_ts == 0 || ts > d.last_ts) {
				d.last_ts = ts;
				d.latest = {
					ts,
					app_name: e.app_name || '',
					host: e.host || '',
					source: e.source || '',
					audit_grp: +(e.audit_grp || 0),
					dst: e.dst || '',
					dport: +(e.dport || 0),
					proto: +(e.proto || 6),
					cos: e.cos != null ? +e.cos : -1
				};
			}
			if (d.first_ts == 0 || ts < d.first_ts)
				d.first_ts = ts;
		}
		if (d.ipv4 == '' && ed.ipv4 != '') d.ipv4 = ed.ipv4;
		if (d.ip == '' && ed.ip != '') d.ip = ed.ip;
		if (e.app_name != '')
			d.apps[e.app_name] = (d.apps[e.app_name] || 0) + 1;
		if (e.host != '')
			d.hosts[e.host] = (d.hosts[e.host] || 0) + 1;
		let sk = e.source || 'other';
		d.sources[sk] = (d.sources[sk] || 0) + 1;
	}

	let top_n = (m, n) => {
		let arr = [];
		for (let k in keys(m))
			push(arr, { name: k, count: m[k] });
		sort(arr, (a, b) => b.count != a.count ? (b.count - a.count) : (a.name < b.name ? -1 : 1));
		return length(arr) > n ? slice(arr, 0, n) : arr;
	};

	let list = [];
	for (let k in keys(by_dev)) {
		let d = by_dev[k];
		let hp = d.mac != '' ? hp_by_mac[d.mac] : null;
		let hh = (d.mac != '' && hw_hosts_by_mac) ? hw_hosts_by_mac[d.mac] : null;
		let hw_monitored = (hh != null || hp != null);
		let hw_acnt = hh != null ? !!hh.hw_acnt : false;
		let host_limited = (hp != null);
		let hw_ul_bytes = 0;
		let hw_dl_bytes = 0;
		if (hh != null) {
			hw_ul_bytes = hh.ul_bytes || 0;
			hw_dl_bytes = hh.dl_bytes || 0;
			if (hp != null) {
				if ((hp.tx_bytes || 0) > hw_ul_bytes)
					hw_ul_bytes = hp.tx_bytes || 0;
				if ((hp.rx_bytes || 0) > hw_dl_bytes)
					hw_dl_bytes = hp.rx_bytes || 0;
			}
		} else if (hp != null) {
			hw_ul_bytes = hp.tx_bytes || 0;
			hw_dl_bytes = hp.rx_bytes || 0;
		}
		let ident = resolve_device_identity(d.mac, d.ipv4 || d.ip, d.hosts, known_names);
		push(list, {
			key: d.key,
			mac: d.mac,
			ip: ident.ip || d.ip,
			ipv4: ident.ipv4,
			display_name: ident.name,
			name_label: ident.label,
			name_suffix: ident.suffix,
			name_source: ident.source,
			events: d.events,
			bytes: d.bytes,
			last_ts: d.last_ts,
			first_ts: d.first_ts,
			unique_domains: length(keys(d.hosts)),
			unique_apps: length(keys(d.apps)),
			sources: d.sources,
			top_apps: top_n(d.apps, 5),
			top_hosts: top_n(d.hosts, 5),
			latest: d.latest,
			hw_monitored,
			hw_acnt,
			host_limited,
			hw_ul_bytes,
			hw_dl_bytes
		});
	}
	sort(list, (a, b) => {
		if (b.last_ts != a.last_ts) return b.last_ts - a.last_ts;
		return b.events - a.events;
	});
	return length(list) > 64 ? slice(list, 0, 64) : list;
};

/**
 * Deduplicate a single device's filtered audit events by domain/app/engine target
 * for clean drill-down inspection without repetitive raw rows.
 */
export function build_audit_log_target_groups(events) {
	let by_t = {};
	for (let e in (events || [])) {
		let host = trim('' + (e.host ?? ''));
		let app = trim('' + (e.app_name ?? ''));
		let src = trim('' + (e.source ?? '')) || 'other';
		let grp = +(e.audit_grp || 0);
		let key = host != ''
			? ('h:' + lc(host))
			: (app != '' ? ('a:' + lc(app)) : (`s:${src}:${grp}`));
		if (!exists(by_t, key)) {
			by_t[key] = {
				key,
				host,
				app_name: app,
				audit_grp: grp,
				source: src,
				cos: e.cos != null ? +e.cos : -1,
				proto: +(e.proto || 6),
				count: 0,
				bytes: 0,
				last_ts: 0,
				first_ts: 0,
				sample_dst: e.dst || '',
				sample_dport: +(e.dport || 0),
				dsts: {}
			};
		}
		let t = by_t[key];
		let ts = +(e.ts || 0);
		t.count++;
		t.bytes += +(e.bytes || 0);
		if (ts > 0) {
			if (t.last_ts == 0 || ts > t.last_ts) {
				t.last_ts = ts;
				t.sample_dst = e.dst || t.sample_dst;
				t.sample_dport = +(e.dport || t.sample_dport);
				t.cos = e.cos != null ? +e.cos : t.cos;
			}
			if (t.first_ts == 0 || ts < t.first_ts)
				t.first_ts = ts;
		}
		if (t.app_name == '' && app != '') t.app_name = app;
		if (t.audit_grp == 0 && grp > 0) t.audit_grp = grp;
		if (e.dst)
			t.dsts[`${e.dst}:${e.dport || 0}`] = true;
	}

	let list = [];
	for (let k in keys(by_t)) {
		let t = by_t[k];
		push(list, {
			key: t.key,
			host: t.host,
			app_name: t.app_name,
			audit_grp: t.audit_grp,
			source: t.source,
			cos: t.cos,
			proto: t.proto,
			count: t.count,
			bytes: t.bytes,
			last_ts: t.last_ts,
			first_ts: t.first_ts,
			sample_dst: t.sample_dst,
			sample_dport: t.sample_dport,
			unique_endpoints: length(keys(t.dsts))
		});
	}
	sort(list, (a, b) => {
		if (b.count != a.count) return b.count - a.count;
		return b.last_ts - a.last_ts;
	});
	return length(list) > 200 ? slice(list, 0, 200) : list;
};

/**
 * Build a 24-bucket stacked activity timeline + Top-6 app/domain swimlane track
 * for a single drilled-down LAN device across all matching audit events.
 */
export function build_audit_device_timeline(events, now_ts) {
	let list = events || [];
	let total = length(list);
	if (total == 0) {
		return {
			total: 0,
			min_ts: 0,
			max_ts: 0,
			bucket_sec: 60,
			buckets: [],
			lanes: []
		};
	}

	let min_ts = 0, max_ts = 0;
	for (let e in list) {
		let ts = +(e.ts || 0);
		if (ts <= 0) continue;
		if (min_ts == 0 || ts < min_ts) min_ts = ts;
		if (ts > max_ts) max_ts = ts;
	}
	if (max_ts == 0) {
		max_ts = (now_ts && now_ts > 0) ? +now_ts : time();
		min_ts = max_ts;
	}

	let n_buckets = 24;
	let span = max_ts - min_ts;
	if (span < 60) {
		span = 60;
		min_ts = max_ts - span;
	}
	let step = span / n_buckets;
	if (step < 1) step = 1;

	let buckets = [];
	let bucket_labels = [];
	for (let i = 0; i < n_buckets; i++) {
		let s_ts = int(min_ts + i * step);
		let e_ts = (i == n_buckets - 1) ? (max_ts + 1) : int(min_ts + (i + 1) * step);
		push(buckets, {
			start_ts: s_ts,
			end_ts: e_ts,
			total: 0,
			matched: 0,
			quic: 0,
			http: 0,
			sni_dns: 0,
			bt_bulk: 0,
			bytes: 0,
			top_label: '',
			top_count: 0
		});
		push(bucket_labels, {});
	}

	/* Track per-target total & sparse bucket hits to pick Top-6 swimlanes */
	let lane_map = {};
	for (let e in list) {
		let ts = +(e.ts || 0);
		if (ts <= 0) continue;
		let bi = int((ts - min_ts) / step);
		if (bi < 0) bi = 0;
		if (bi >= n_buckets) bi = n_buckets - 1;

		let b = buckets[bi];
		let src = e.source || 'other';
		b.total++;
		b.bytes += +(e.bytes || 0);
		if (src == 'tls_sni' || src == 'oaf_bytes')
			b.matched++;
		else if (src == 'quic_sni')
			b.quic++;
		else if (src == 'http_host')
			b.http++;
		else if (src == 'audit_sni' || src == 'audit_dns')
			b.sni_dns++;
		else
			b.bt_bulk++;

		let app = trim('' + (e.app_name ?? ''));
		let host = trim('' + (e.host ?? ''));
		let lbl = app != '' ? app : (host != '' ? host : src);
		let is_app = app != '';
		let is_host = !is_app && host != '';
		let lkey = (is_app ? 'a:' : (is_host ? 'h:' : 's:')) + lc(lbl);

		let bl = bucket_labels[bi];
		bl[lbl] = (bl[lbl] || 0) + 1;

		if (!exists(lane_map, lkey)) {
			lane_map[lkey] = {
				key: lkey,
				label: lbl,
				is_app,
				is_host,
				source: src,
				total: 0,
				bins: {},
				ts_list: []
			};
		}
		let lm = lane_map[lkey];
		lm.total++;
		let bsk = '' + bi;
		lm.bins[bsk] = (lm.bins[bsk] || 0) + 1;
		push(lm.ts_list, ts);
	}

	for (let i = 0; i < n_buckets; i++) {
		let bl = bucket_labels[i];
		let best_l = '', best_c = 0;
		for (let k in keys(bl)) {
			if (bl[k] > best_c) {
				best_c = bl[k];
				best_l = k;
			}
		}
		buckets[i].top_label = best_l;
		buckets[i].top_count = best_c;
	}

	let lane_arr = [];
	for (let k in keys(lane_map))
		push(lane_arr, lane_map[k]);
	sort(lane_arr, (a, b) => b.total != a.total ? (b.total - a.total) : (a.label < b.label ? -1 : 1));
	if (length(lane_arr) > 12)
		lane_arr = slice(lane_arr, 0, 12);

	/* Adaptive session merge gap for clean horizontal Gantt spans (45s..300s) */
	let merge_gap = int(span / 28);
	if (merge_gap < 45) merge_gap = 45;
	if (merge_gap > 300) merge_gap = 300;

	let lanes = [];
	for (let lm in lane_arr) {
		let pts = [];
		for (let i = 0; i < n_buckets; i++) {
			let c = lm.bins['' + i] || 0;
			if (c > 0)
				push(pts, { i, count: c });
		}
		let tsl = lm.ts_list;
		sort(tsl, (a, b) => a - b);
		let segs = [];
		let cur = null;
		for (let ts in tsl) {
			if (!cur || (ts - cur.e) > merge_gap) {
				cur = { s: ts, e: ts, count: 1 };
				push(segs, cur);
			} else {
				cur.e = ts;
				cur.count++;
			}
		}
		let active_sec = 0;
		for (let sg in segs)
			active_sec += (sg.e > sg.s) ? (sg.e - sg.s) : 1;
		push(lanes, {
			label: lm.label,
			is_app: lm.is_app,
			is_host: lm.is_host,
			source: lm.source,
			total: lm.total,
			active_sec,
			first_ts: length(tsl) > 0 ? tsl[0] : 0,
			last_ts: length(tsl) > 0 ? tsl[length(tsl) - 1] : 0,
			segments: segs,
			bins: pts
		});
	}

	return {
		total,
		min_ts,
		max_ts,
		bucket_sec: int(step),
		merge_gap,
		buckets,
		lanes
	};
};

/**
 * Hardware-adaptive USB storage discovery:
 *   - has_usb_host: true if the board exposes USB host controllers (/sys/bus/usb/devices/usb*)
 *   - mounts: writable mounted external USB/block filesystems (never internal flash /overlay)
 */
export function discover_usb_storage() {
	let usb_hosts = glob('/sys/bus/usb/devices/usb*') || [];
	let has_usb_host = length(usb_hosts) > 0;
	let mounts = [];

	let raw = readfile('/proc/mounts') || '';
	let skip_fs = {
		tmpfs: true, devtmpfs: true, proc: true, sysfs: true, debugfs: true,
		overlay: true, squashfs: true, ubifs: true, jffs2: true, cgroup: true,
		cgroup2: true, pstore: true, securityfs: true, devpts: true, ramfs: true
	};

	for (let line in split(raw, '\n')) {
		let p = split(trim(line), /\s+/);
		if (length(p) < 4)
			continue;
		let dev = p[0], mnt = p[1], fstype = p[2], opts = p[3];
		if (exists(skip_fs, fstype))
			continue;
		if (substr(dev, 0, 7) != '/dev/sd' && substr(dev, 0, 11) != '/dev/mmcblk' && substr(dev, 0, 9) != '/dev/nvme')
			continue;
		if (mnt == '/' || substr(mnt, 0, 5) == '/rom/' || mnt == '/rom' || substr(mnt, 0, 9) == '/overlay/')
			continue;
		let is_rw = index(',' + opts + ',', ',rw,') >= 0;
		if (!is_rw)
			continue;
		push(mounts, { dev, path: mnt, fstype });
	}
	return { has_usb_host, mounts };
};

/**
 * Build compact pre-aggregated datasets for interactive visual audit charts:
 *   - timeline: 24-bucket event activity histogram (matched/quic/tls/http/dns)
 *   - top_domains: top 10 visited domains/SNIs with hit & client counts
 *   - flow_matrix: top 6 LAN devices <-> top 7 apps/groups Sankey links
 */
export function build_audit_visual_stats(events, ip_to_mac, now_ts, dev_name_map) {
	let list = events || [];
	let end_ts = now_ts && now_ts > 0 ? +now_ts : time();
	let min_ts = end_ts;
	let max_ts = 0;

	let dom_map = {};
	let dev_totals = {};
	let dev_meta = {};
	let dev_has_v4 = {};
	let tgt_totals = {};
	let tgt_meta = {};
	let pair_counts = {};

	let dev_cache = {};
	for (let e in list) {
		let ts = +(e.ts || 0);
		if (ts > 0) {
			if (ts < min_ts) min_ts = ts;
			if (ts > max_ts) max_ts = ts;
		}

		let ed = resolve_audit_event_device(e, ip_to_mac, dev_cache);
		if (ed) {
			let mac = ed.mac;
			let dkey = ed.key;
			dev_totals[dkey] = (dev_totals[dkey] || 0) + 1;
			if (!exists(dev_meta, dkey)) {
				dev_meta[dkey] = { key: dkey, mac, ip: ed.ipv4 || ed.ip };
				dev_has_v4[dkey] = (ed.ipv4 != '');
			} else if (!dev_has_v4[dkey] && ed.ipv4 != '') {
				dev_meta[dkey].ip = ed.ipv4;
				dev_has_v4[dkey] = true;
			}

			/* Target node: matched app_name if known, otherwise DPI group bucket */
			let t_id = e.app_name != '' ? ('app:' + e.app_name) : ('grp:' + (e.audit_grp || 31));
			let t_name = e.app_name != '' ? e.app_name : ('#' + (e.audit_grp || 31));
			tgt_totals[t_id] = (tgt_totals[t_id] || 0) + 1;
			if (!exists(tgt_meta, t_id))
				tgt_meta[t_id] = { id: t_id, name: t_name, is_app: e.app_name != '', grp: +(e.audit_grp || 0) };

			let pkey = dkey + '\t' + t_id;
			pair_counts[pkey] = (pair_counts[pkey] || 0) + 1;

			if (e.host != '') {
				if (!exists(dom_map, e.host)) {
					dom_map[e.host] = {
						host: e.host,
						count: 0,
						grp: +(e.audit_grp || 0),
						app_name: e.app_name || '',
						source: e.source || '',
						last_ts: ts,
						devs: {}
					};
				}
				let dm = dom_map[e.host];
				dm.count++;
				dm.devs[dkey] = true;
				if (ts > dm.last_ts) dm.last_ts = ts;
				if (dm.app_name == '' && e.app_name != '') dm.app_name = e.app_name;
			}
		}
	}

	/* 1. 24-bucket adaptive timeline */
	let n_buckets = 24;
	if (max_ts > end_ts) end_ts = max_ts;
	let span = end_ts - min_ts;
	if (span < 120) {
		span = 120;
		min_ts = end_ts - span;
	}
	let step = int((span + n_buckets - 1) / n_buckets);
	if (step < 5) step = 5;
	let start_ts = end_ts - step * n_buckets;

	let timeline = [];
	for (let i = 0; i < n_buckets; i++) {
		push(timeline, {
			start: start_ts + i * step,
			end: start_ts + (i + 1) * step,
			total: 0,
			app: 0,
			quic: 0,
			tls: 0,
			http: 0,
			dns: 0
		});
	}
	for (let e in list) {
		let ts = +(e.ts || 0);
		if (ts < start_ts) continue;
		let idx = int((ts - start_ts) / step);
		if (idx < 0) idx = 0;
		if (idx >= n_buckets) idx = n_buckets - 1;
		let b = timeline[idx];
		b.total++;
		if (e.app_name != '') b.app++;
		if (e.source == 'quic_sni') b.quic++;
		else if (e.source == 'http_host') b.http++;
		else if (e.source == 'audit_dns') b.dns++;
		else b.tls++;
	}

	/* 2. Top 10 domains */
	let top_domains = [];
	for (let h in keys(dom_map)) {
		let dm = dom_map[h];
		push(top_domains, {
			host: dm.host,
			count: dm.count,
			devices: length(keys(dm.devs)),
			grp: dm.grp,
			app_name: dm.app_name,
			source: dm.source,
			last_ts: dm.last_ts
		});
	}
	sort(top_domains, (a, b) => b.count != a.count ? (b.count - a.count) : (b.last_ts - a.last_ts));
	if (length(top_domains) > 10)
		top_domains = slice(top_domains, 0, 10);

	/* 3. Device <-> Target Sankey flow matrix (top 6 devices x top 7 targets) */
	let dev_keys = keys(dev_totals);
	sort(dev_keys, (a, b) => dev_totals[b] - dev_totals[a]);
	if (length(dev_keys) > 6) dev_keys = slice(dev_keys, 0, 6);

	let tgt_keys = keys(tgt_totals);
	sort(tgt_keys, (a, b) => tgt_totals[b] - tgt_totals[a]);
	if (length(tgt_keys) > 7) tgt_keys = slice(tgt_keys, 0, 7);

	let dev_idx = {};
	let s_devs = [];
	for (let i = 0; i < length(dev_keys); i++) {
		let k = dev_keys[i];
		dev_idx[k] = i;
		let dm = dev_meta[k];
		let nm = dev_name_map && (dev_name_map[k] || (dm.mac != '' && dev_name_map[dm.mac]) || (dm.ip != '' && dev_name_map[dm.ip]));
		push(s_devs, {
			...dm,
			ip: (nm && nm.ip) ? nm.ip : dm.ip,
			display_name: nm ? (nm.name || '') : '',
			name_label: nm ? (nm.label || '') : '',
			name_suffix: nm ? (nm.suffix || '') : '',
			name_source: nm ? (nm.source || '') : '',
			count: dev_totals[k]
		});
	}
	let tgt_idx = {};
	let s_tgts = [];
	for (let i = 0; i < length(tgt_keys); i++) {
		let k = tgt_keys[i];
		tgt_idx[k] = i;
		push(s_tgts, { ...tgt_meta[k], count: tgt_totals[k] });
	}
	let links = [];
	for (let pk in keys(pair_counts)) {
		let parts = split(pk, '\t');
		if (length(parts) != 2) continue;
		if (!exists(dev_idx, parts[0]) || !exists(tgt_idx, parts[1])) continue;
		push(links, {
			src: dev_idx[parts[0]],
			dst: tgt_idx[parts[1]],
			count: pair_counts[pk]
		});
	}
	sort(links, (a, b) => b.count - a.count);

	return {
		bucket_sec: step,
		timeline,
		top_domains,
		flow_matrix: {
			devices: s_devs,
			targets: s_tgts,
			links
		}
	};
};

/**
 * Single-pass combined dashboard aggregator for audit_status RPC.
 * Replaces 5 separate passes over 4096 events (profiles + log_device_groups +
 * src_counts/unique_hosts + visual stats) and preserves Airoha QDMA 64-bit HW ACNT_G2 counters.
 */
export function build_audit_dashboard_agg(events, hostpol_items, ip_to_mac, known_names, now_ts, hw_hosts_by_mac) {
	let list = events || [];
	let end_ts = now_ts && now_ts > 0 ? +now_ts : time();
	let min_ts = end_ts;
	let max_ts = 0;

	let hp_by_mac = {};
	for (let h in (hostpol_items || [])) {
		if (h && h.mac)
			hp_by_mac[lc(h.mac)] = h;
	}

	let by_dev = {};
	let dom_map = {};
	let unique_hosts = {};
	let src_counts = { tls_sni: 0, quic_sni: 0, http_host: 0, audit_sni: 0, audit_dns: 0, other: 0 };
	let tgt_totals = {};
	let tgt_meta = {};
	let pair_counts = {};
	let dev_cache = {};
	let fast_lan = {};

	for (let e in list) {
		let ts = +(e.ts || 0);
		if (ts > 0) {
			if (ts < min_ts) min_ts = ts;
			if (ts > max_ts) max_ts = ts;
		}
		let host = e.host || '';
		if (host != '')
			unique_hosts[host] = true;
		let src_k = e.source || '';
		if (exists(src_counts, src_k)) src_counts[src_k]++;
		else src_counts.other++;

		let fk = (e.mac || '') + '|' + (e.src || '');
		let ed = fast_lan[fk];
		if (!ed) {
			ed = resolve_audit_event_device(e, ip_to_mac, dev_cache);
			if (!ed)
				continue;
			if (ed.src_safe)
				fast_lan[fk] = ed;
		}

		let key = ed.key;
		let d = by_dev[key];
		if (!d) {
			d = by_dev[key] = {
				key,
				mac: ed.mac,
				ip: ed.ip,
				ipv4: ed.ipv4,
				events: 0,
				bytes: 0,
				last_ts: 0,
				first_ts: 0,
				apps: {},
				hosts: {},
				sources: {},
				latest: null
			};
		}
		d.events++;
		d.bytes += +(e.bytes || 0);
		if (ts > 0) {
			if (d.last_ts == 0 || ts > d.last_ts) {
				d.last_ts = ts;
				d.latest = {
					ts,
					app_name: e.app_name || '',
					host,
					source: src_k,
					audit_grp: +(e.audit_grp || 0),
					dst: e.dst || '',
					dport: +(e.dport || 0),
					proto: +(e.proto || 6),
					cos: e.cos != null ? +e.cos : -1
				};
			}
			if (d.first_ts == 0 || ts < d.first_ts)
				d.first_ts = ts;
		}
		if (d.ipv4 == '' && ed.ipv4 != '') d.ipv4 = ed.ipv4;
		if (d.ip == '' && ed.ip != '') d.ip = ed.ip;

		let app_name = e.app_name || '';
		if (app_name != '')
			d.apps[app_name] = (d.apps[app_name] || 0) + 1;
		if (host != '') {
			d.hosts[host] = (d.hosts[host] || 0) + 1;
			let dm = dom_map[host];
			if (!dm) {
				dm = dom_map[host] = {
					host,
					count: 0,
					grp: +(e.audit_grp || 0),
					app_name,
					source: src_k,
					last_ts: ts,
					devs: {}
				};
			}
			dm.count++;
			dm.devs[key] = true;
			if (ts > dm.last_ts) dm.last_ts = ts;
			if (dm.app_name == '' && app_name != '') dm.app_name = app_name;
		}
		let sk = src_k != '' ? src_k : 'other';
		d.sources[sk] = (d.sources[sk] || 0) + 1;

		let grp_n = +(e.audit_grp || 0);
		let t_id = app_name != '' ? ('app:' + app_name) : ('grp:' + (grp_n || 31));
		tgt_totals[t_id] = (tgt_totals[t_id] || 0) + 1;
		if (!exists(tgt_meta, t_id))
			tgt_meta[t_id] = { id: t_id, name: app_name != '' ? app_name : ('#' + (grp_n || 31)), is_app: app_name != '', grp: grp_n };
		let pkey = key + '\t' + t_id;
		pair_counts[pkey] = (pair_counts[pkey] || 0) + 1;
	}

	let top_n = (m, n) => {
		let arr = [];
		for (let k in keys(m))
			push(arr, { name: k, count: m[k] });
		sort(arr, (a, b) => b.count != a.count ? (b.count - a.count) : (a.name < b.name ? -1 : 1));
		return length(arr) > n ? slice(arr, 0, n) : arr;
	};

	let calc_hw_counters = (mac) => {
		let hp = mac != '' ? hp_by_mac[mac] : null;
		let hh = (mac != '' && hw_hosts_by_mac) ? hw_hosts_by_mac[mac] : null;
		let hw_monitored = (hh != null || hp != null);
		let hw_acnt = hh != null ? !!hh.hw_acnt : false;
		let host_limited = (hp != null);
		let hw_ul_bytes = 0;
		let hw_dl_bytes = 0;
		if (hh != null) {
			hw_ul_bytes = hh.ul_bytes || 0;
			hw_dl_bytes = hh.dl_bytes || 0;
			if (hp != null) {
				if ((hp.tx_bytes || 0) > hw_ul_bytes)
					hw_ul_bytes = hp.tx_bytes || 0;
				if ((hp.rx_bytes || 0) > hw_dl_bytes)
					hw_dl_bytes = hp.rx_bytes || 0;
			}
		} else if (hp != null) {
			hw_ul_bytes = hp.tx_bytes || 0;
			hw_dl_bytes = hp.rx_bytes || 0;
		}
		return { hw_monitored, hw_acnt, host_limited, hw_ul_bytes, hw_dl_bytes };
	};

	let devices = [];
	let log_device_groups = [];
	let dev_name_map = {};
	let seen_macs = {};

	for (let k in keys(by_dev)) {
		let d = by_dev[k];
		if (d.mac != '')
			seen_macs[d.mac] = true;
		let hw = calc_hw_counters(d.mac);
		let ident = resolve_device_identity(d.mac, d.ipv4 || d.ip, d.hosts, known_names);
		let top_apps = top_n(d.apps, 5);
		let top_hosts = top_n(d.hosts, 5);
		let prof = {
			key: d.key,
			mac: d.mac,
			ip: ident.ip || d.ip,
			ipv4: ident.ipv4,
			display_name: ident.name,
			name_label: ident.label,
			name_suffix: ident.suffix,
			name_source: ident.source,
			events: d.events,
			last_ts: d.last_ts,
			hw_monitored: hw.hw_monitored,
			hw_acnt: hw.hw_acnt,
			host_limited: hw.host_limited,
			hw_ul_bytes: hw.hw_ul_bytes,
			hw_dl_bytes: hw.hw_dl_bytes,
			top_apps,
			top_hosts
		};
		push(devices, prof);
		push(log_device_groups, {
			key: d.key,
			mac: d.mac,
			ip: ident.ip || d.ip,
			ipv4: ident.ipv4,
			display_name: ident.name,
			name_label: ident.label,
			name_suffix: ident.suffix,
			name_source: ident.source,
			events: d.events,
			bytes: d.bytes,
			last_ts: d.last_ts,
			first_ts: d.first_ts,
			unique_domains: length(keys(d.hosts)),
			unique_apps: length(keys(d.apps)),
			sources: d.sources,
			top_apps,
			top_hosts,
			latest: d.latest,
			hw_monitored: hw.hw_monitored,
			hw_acnt: hw.hw_acnt,
			host_limited: hw.host_limited,
			hw_ul_bytes: hw.hw_ul_bytes,
			hw_dl_bytes: hw.hw_dl_bytes
		});
		let nrec = {
			name: prof.display_name || prof.ip || prof.mac,
			label: prof.name_label || '',
			suffix: prof.name_suffix || '',
			source: prof.name_source || 'ip',
			ip: prof.ipv4 || prof.ip || ''
		};
		if (prof.mac != '') dev_name_map[prof.mac] = nrec;
		else if (prof.ip != '') dev_name_map[prof.ip] = nrec;
	}

	/* Ensure monitored HostPol & active QDMA HW accounting devices appear even with 0 recent events */
	let extra_macs = {};
	for (let mac in keys(hp_by_mac))
		if (!seen_macs[mac]) extra_macs[mac] = true;
	if (hw_hosts_by_mac) {
		for (let raw_mac in keys(hw_hosts_by_mac)) {
			let hh = hw_hosts_by_mac[raw_mac];
			if (!hh || ((hh.ul_bytes || 0) + (hh.dl_bytes || 0)) <= 0)
				continue;
			let mac = lc(hh.mac || raw_mac);
			if (mac != '' && !seen_macs[mac])
				extra_macs[mac] = true;
		}
	}
	for (let mac in keys(extra_macs)) {
		let hw = calc_hw_counters(mac);
		let ident = resolve_device_identity(mac, '', {}, known_names);
		let prof = {
			key: mac,
			mac,
			ip: ident.ip || '',
			ipv4: ident.ipv4,
			display_name: ident.name,
			name_label: ident.label,
			name_suffix: ident.suffix,
			name_source: ident.source,
			events: 0,
			last_ts: 0,
			hw_monitored: hw.hw_monitored,
			hw_acnt: hw.hw_acnt,
			host_limited: hw.host_limited,
			hw_ul_bytes: hw.hw_ul_bytes,
			hw_dl_bytes: hw.hw_dl_bytes,
			top_apps: [],
			top_hosts: []
		};
		push(devices, prof);
		dev_name_map[mac] = {
			name: prof.display_name || prof.ip || mac,
			label: prof.name_label || '',
			suffix: prof.name_suffix || '',
			source: prof.name_source || 'ip',
			ip: prof.ipv4 || prof.ip || ''
		};
	}

	sort(devices, (a, b) => {
		if (b.events != a.events) return b.events - a.events;
		return (b.hw_ul_bytes + b.hw_dl_bytes) - (a.hw_ul_bytes + a.hw_dl_bytes);
	});
	if (length(devices) > 64)
		devices = slice(devices, 0, 64);

	sort(log_device_groups, (a, b) => {
		if (b.last_ts != a.last_ts) return b.last_ts - a.last_ts;
		return b.events - a.events;
	});
	if (length(log_device_groups) > 64)
		log_device_groups = slice(log_device_groups, 0, 64);

	/* 24-bucket adaptive timeline */
	let n_buckets = 24;
	if (max_ts > end_ts) end_ts = max_ts;
	let span = end_ts - min_ts;
	if (span < 120) {
		span = 120;
		min_ts = end_ts - span;
	}
	let step = int((span + n_buckets - 1) / n_buckets);
	if (step < 5) step = 5;
	let start_ts = end_ts - step * n_buckets;

	let timeline = [];
	for (let i = 0; i < n_buckets; i++) {
		push(timeline, {
			start: start_ts + i * step,
			end: start_ts + (i + 1) * step,
			total: 0,
			app: 0,
			quic: 0,
			tls: 0,
			http: 0,
			dns: 0
		});
	}
	for (let e in list) {
		let ts = +(e.ts || 0);
		if (ts < start_ts) continue;
		let idx = int((ts - start_ts) / step);
		if (idx < 0) idx = 0;
		if (idx >= n_buckets) idx = n_buckets - 1;
		let b = timeline[idx];
		b.total++;
		if (e.app_name != '') b.app++;
		if (e.source == 'quic_sni') b.quic++;
		else if (e.source == 'http_host') b.http++;
		else if (e.source == 'audit_dns') b.dns++;
		else b.tls++;
	}

	/* Top 10 domains */
	let top_domains = [];
	for (let h in keys(dom_map)) {
		let dm = dom_map[h];
		push(top_domains, {
			host: dm.host,
			count: dm.count,
			devices: length(keys(dm.devs)),
			grp: dm.grp,
			app_name: dm.app_name,
			source: dm.source,
			last_ts: dm.last_ts
		});
	}
	sort(top_domains, (a, b) => b.count != a.count ? (b.count - a.count) : (b.last_ts - a.last_ts));
	if (length(top_domains) > 10)
		top_domains = slice(top_domains, 0, 10);

	/* Sankey flow matrix (top 6 active devices x top 7 targets) */
	let dev_keys = keys(by_dev);
	sort(dev_keys, (a, b) => by_dev[b].events - by_dev[a].events);
	if (length(dev_keys) > 6) dev_keys = slice(dev_keys, 0, 6);

	let tgt_keys = keys(tgt_totals);
	sort(tgt_keys, (a, b) => tgt_totals[b] - tgt_totals[a]);
	if (length(tgt_keys) > 7) tgt_keys = slice(tgt_keys, 0, 7);

	let dev_idx = {};
	let s_devs = [];
	for (let i = 0; i < length(dev_keys); i++) {
		let k = dev_keys[i];
		dev_idx[k] = i;
		let dm = by_dev[k];
		let nm = dev_name_map[k] || (dm.mac != '' && dev_name_map[dm.mac]) || (dm.ip != '' && dev_name_map[dm.ip]);
		push(s_devs, {
			key: dm.key,
			mac: dm.mac,
			ip: (nm && nm.ip) ? nm.ip : (dm.ipv4 || dm.ip),
			display_name: nm ? (nm.name || '') : '',
			name_label: nm ? (nm.label || '') : '',
			name_suffix: nm ? (nm.suffix || '') : '',
			name_source: nm ? (nm.source || '') : '',
			count: dm.events
		});
	}
	let tgt_idx = {};
	let s_tgts = [];
	for (let i = 0; i < length(tgt_keys); i++) {
		let k = tgt_keys[i];
		tgt_idx[k] = i;
		push(s_tgts, { ...tgt_meta[k], count: tgt_totals[k] });
	}
	let links = [];
	for (let pk in keys(pair_counts)) {
		let parts = split(pk, '\t');
		if (length(parts) != 2) continue;
		if (!exists(dev_idx, parts[0]) || !exists(tgt_idx, parts[1])) continue;
		push(links, {
			src: dev_idx[parts[0]],
			dst: tgt_idx[parts[1]],
			count: pair_counts[pk]
		});
	}
	sort(links, (a, b) => b.count - a.count);

	let recent_events = length(list) > 10 ? slice(list, 0, 10) : list;
	for (let re in recent_events) {
		if (re.mac == '' && ip_to_mac && ip_to_mac[re.src])
			re.mac = ip_to_mac[re.src];
	}

	return {
		devices,
		log_device_groups,
		dev_name_map,
		unique_hosts_cnt: length(keys(unique_hosts)),
		src_counts,
		visual: {
			bucket_sec: step,
			timeline,
			top_domains,
			flow_matrix: {
				devices: s_devs,
				targets: s_tgts,
				links
			}
		},
		recent_events
	};
};

/* Detect whether `dnsmasq --version` includes compiled-in `nftset` support.
 * Vanilla OpenWrt ships basic `dnsmasq` (`no-nftset`), while `dnsmasq-full` ships `nftset`. */
export function parse_dnsmasq_nftset_support(version_text) {
	if (type(version_text) != 'string' || version_text == '')
		return false;
	for (let line in split(version_text, '\n')) {
		if (index(line, 'Compile time options:') < 0)
			continue;
		let opts = split(trim(line), /\s+/);
		if (index(opts, 'nftset') >= 0)
			return true;
		if (index(opts, 'no-nftset') >= 0)
			return false;
	}
	return false;
}
