// SPDX-License-Identifier: GPL-2.0-only
'use strict';

import { lsdir, readfile, readlink, stat } from 'fs';

export const HOSTPOL_MAX_ENTRIES = 128;
export const HOSTPOL_MAX_VMETERS = 128;
export const HOSTPOL_RATE_MAX_KBPS = 32767999;
export const HOST_BLOCK_MAX_ENTRIES = 64;

export const TBF_MIN_BURST = 16384;
export const TBF_MAX_BURST = 1048320;
export const TBF_DEFAULT_BURST = 65536;
export const INGRESS_MIN_BURST = 4096;
export const VOQ_COUNT = 8;
export const COS_MAX = 7;
export const QOS_POL_BURST_MAX = 4095;
export const FLOW_SLOTS_MAX = 160;
export const GROUP_SLOTS_MAX = 64;

export const DOS_TYPES = [
	'icmp_flood', 'fin_flood', 'syn_flood', 'syn_with_data',
	'udp_bomb', 'ping_of_death', 'icmp_fragment', 'tcp_frag_error',
	'tcp_short_hdr', 'syn1024', 'null_scan', 'xma_scan',
	'syn_fin_scan', 'blat_attacks', 'land_attacks', 'smac_eq_dmac'
];

export const DOS_DEFAULT_ICMP_TH = 1000;
export const DOS_DEFAULT_FIN_TH = 2000;
export const DOS_DEFAULT_SYN_TH = 2000;
/* Physical ingress ports 0..7 (NI LAN ports 0..6 + PON port 7), excluding CPU ports 16..23. */
export const DOS_DEFAULT_PORT_MASK = '0x00000000000000ff';
export const UNSUPPORTED_ASIC_REASON = 'Not exposed on Airoha AN7581 hardware';

export function unsupported_hw_block(extra) {
	let out = {
		available: false,
		supported: false,
		reason: UNSUPPORTED_ASIC_REASON
	};
	if (type(extra) == 'object') {
		for (let k, v in extra)
			out[k] = v;
	}
	return out;
};

export const NFT_INCLUDE_PATH = '/etc/nftables.d/90-airoha-qos.nft';
export const APP_CATALOG_PATH = '/usr/share/airoha-qos/app_signatures.json';
export const APP_CATALOG_CUSTOM_PATH = '/etc/airoha-qos/app_signatures.json';
export const APP_CATALOG_MAX_APPS = 16384;

export const DEFAULT_APP_CATEGORIES = [
	{ id: 'mobile_game', name: 'Mobile Games', default_cos: 6, desc: 'Honor of Kings, Peacekeeper Elite, Genshin Impact, TFT Mobile, etc.', count: 0 },
	{ id: 'pc_game', name: 'PC Games', default_cos: 6, desc: 'League of Legends, Steam, WeGame, DNF, World of Warcraft, etc.', count: 0 },
	{ id: 'voice_meeting', name: 'Meetings & Voice', default_cos: 6, desc: 'Tencent Meeting, WeChat/QQ/DingTalk/WeCom voice & video calls', count: 0 },
	{ id: 'remote_desk', name: 'Remote Desktop', default_cos: 5, desc: 'Sunlogin, TeamViewer, Microsoft Remote Desktop', count: 0 },
	{ id: 'education', name: 'Online Education', default_cos: 5, desc: 'Online classroom and live course platforms', count: 0 },
	{ id: 'im_chat', name: 'Messaging', default_cos: 5, desc: 'WeChat, QQ, TIM, DingTalk messaging', count: 0 },
	{ id: 'video_live', name: 'Video & Live', default_cos: 4, desc: 'Video streaming and live broadcast platforms', count: 0 },
	{ id: 'finance', name: 'Finance & Banking', default_cos: 5, desc: 'Stock quotes, trading, and banking payments', count: 0 },
	{ id: 'download_bulk', name: 'Downloads & Cloud (Low)', default_cos: 0, desc: 'Xunlei, app stores, bulk downloads, and cloud drives (deprioritized)', count: 0 },
	{ id: 'custom', name: 'Custom Apps', default_cos: 5, desc: 'User-defined or batch-imported app signatures', count: 0 }
];

export function app_catalog_custom_path() {
	return getenv('AIROHA_APP_CATALOG_CUSTOM') || APP_CATALOG_CUSTOM_PATH;
};

export const DSCP_MAP = {
	cs0: 0, df: 0, le: 1,
	cs1: 8, af11: 10, af12: 12, af13: 14,
	cs2: 16, af21: 18, af22: 20, af23: 22,
	cs3: 24, af31: 26, af32: 28, af33: 30,
	cs4: 32, af41: 34, af42: 36, af43: 38,
	cs5: 40, va: 44, nqb: 45, ef: 46,
	cs6: 48, cs7: 56
};

const NETDEV_RE = /^[a-zA-Z0-9][a-zA-Z0-9._-]{0,14}$/;
const MAC_RE = /^([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}$/;
const IPV4_PART_RE = /^([0-9]{1,3})\.([0-9]{1,3})\.([0-9]{1,3})\.([0-9]{1,3})(\/([0-9]{1,2}))?$/;
const IPV6_PART_RE = /^([0-9a-fA-F:]+)(\/([0-9]{1,3}))?$/;
const DOMAIN_CHARS_RE = /^[a-z0-9.-]+$/;

export function te_dir() {
	return getenv('AIROHA_TE_DEBUGFS') || '/sys/kernel/debug/airoha_te';
};

export function te_file(name) {
	return te_dir() + '/' + name;
};

export function sys_net_dir() {
	return getenv('AIROHA_SYS_NET') || '/sys/class/net';
};

export function is_truthy(v) {
	return v === true || v === 1 || v === '1' || v === 'true' || v === 'on' || v === 'yes';
};

export function parse_uint(v, min_val, max_val) {
	if (v == null)
		return null;
	let s = trim('' + v);
	if (!match(s, /^[0-9]+$/))
		return null;
	let n = +s;
	if (min_val != null && n < min_val)
		return null;
	if (max_val != null && n > max_val)
		return null;
	return n;
};

/**
 * Normalize a unicast MAC address to lowercase xx:xx:xx:xx:xx:xx.
 * Rejects all-zero, broadcast, and multicast addresses.
 */
export function normalize_mac(v) {
	if (v == null)
		return null;
	let s = lc(trim('' + v));
	if (!match(s, MAC_RE))
		return null;
	if (s == '00:00:00:00:00:00' || s == 'ff:ff:ff:ff:ff:ff')
		return null;
	let first_byte = hex(substr(s, 0, 2));
	if (first_byte & 1)
		return null;
	return s;
};

export function valid_netdev_name(name) {
	if (name == null)
		return false;
	let s = '' + name;
	if (s == 'lo' || index(s, '..') >= 0)
		return false;
	return match(s, NETDEV_RE) != null;
};

export function discover_ni_ports() {
	let base = sys_net_dir();
	let entries = lsdir(base);
	if (entries == null)
		return [];
	let out = [];
	for (let name in entries) {
		if (!valid_netdev_name(name))
			continue;
		let drv = readlink(base + '/' + name + '/device/driver');
		let drv_name = '';
		if (drv != null) {
			let parts = split(drv, '/');
			drv_name = parts[length(parts) - 1] || '';
		}
		let is_airoha_drv = drv_name == 'airoha_eth' || drv_name == 'airoha-eth' ||
			index(drv_name, 'airoha') >= 0 || substr(drv_name, 0, 6) == 'mt7530' ||
			substr(drv_name, 0, 6) == 'an7581';
		let is_pon = drv_name == 'airoha-xpon' || drv_name == 'airoha_xpon' ||
			match(name, /^pon[0-9]+$/) != null;
		let is_ni = (is_airoha_drv && !is_pon) ||
			match(name, /^lan[0-9]+$/) != null ||
			(drv_name == '' && match(name, /^eth[0-9]+$/) != null);
		if (!is_ni && !is_pon)
			continue;
		let oper = trim(readfile(base + '/' + name + '/operstate') || '');
		let speed = parse_uint(readfile(base + '/' + name + '/speed'), 0, 100000);
		let carrier = parse_uint(readfile(base + '/' + name + '/carrier'), 0, 1);
		let hw_port = null;
		if (is_pon) {
			hw_port = 7;
		} else {
			let ml = match(name, /^lan([0-9]+)$/);
			let me = match(name, /^eth([0-9]+)$/);
			if (ml != null) {
				hw_port = +ml[1];
			} else {
				let reg = readfile(base + '/' + name + '/of_node/reg');
				if (reg != null && length(reg) >= 4)
					hw_port = (ord(reg, 0) << 24) | (ord(reg, 1) << 16) | (ord(reg, 2) << 8) | ord(reg, 3);
				else if (me != null)
					hw_port = +me[1];
			}
		}
		push(out, {
			device: name,
			driver: drv_name != '' ? drv_name : (is_pon ? 'airoha-xpon' : 'airoha_eth'),
			hw_port: hw_port,
			operstate: oper != '' ? oper : 'unknown',
			speed: speed,
			carrier: carrier == 1
		});
	}
	sort(out, (a, b) => a.device < b.device ? -1 : (a.device > b.device ? 1 : 0));
	return out;
};

/**
 * Validate IPv4 or IPv6 address/CIDR literal. Returns { family: 'ip'|'ip6', value: str } or null.
 */
export function normalize_ip(v) {
	if (v == null)
		return null;
	let s = trim('' + v);
	if (s == '')
		return null;
	let m4 = match(s, IPV4_PART_RE);
	if (m4 != null) {
		for (let i = 1; i <= 4; i++) {
			if (+m4[i] > 255)
				return null;
		}
		if (m4[6] != null && +m4[6] > 32)
			return null;
		return { family: 'ip', value: s };
	}
	let m6 = match(s, IPV6_PART_RE);
	if (m6 != null && index(m6[1], ':') >= 0 && index(m6[1], ':::') < 0) {
		let colons = split(m6[1], '::');
		if (length(colons) > 2)
			return null;
		let groups = 0;
		for (let half in colons) {
			if (half == '')
				continue;
			let parts = split(half, ':');
			for (let g in parts) {
				if (!match(g, /^[0-9a-fA-F]{1,4}$/))
					return null;
			}
			groups += length(parts);
		}
		if (length(colons) == 1 && groups != 8)
			return null;
		if (length(colons) == 2 && groups > 7)
			return null;
		if (m6[3] != null && +m6[3] > 128)
			return null;
		return { family: 'ip6', value: lc(s) };
	}
	return null;
};

/**
 * Parse a port, port range ("start-end"), or comma-separated list thereof.
 * Returns normalized nft expression (e.g. "3074", "3074-3080", or "{ 80, 443 }"), else null.
 */
export function format_port_expr(v) {
	if (v == null)
		return null;
	let raw = trim('' + v);
	if (raw == '')
		return null;
	let tokens = [];
	for (let item in split(raw, ',')) {
		let tok = trim(item);
		if (tok == '')
			return null;
		let range_m = match(tok, /^([0-9]+)-([0-9]+)$/);
		if (range_m != null) {
			let a = parse_uint(range_m[1], 1, 65535);
			let b = parse_uint(range_m[2], 1, 65535);
			if (a == null || b == null || a > b)
				return null;
			push(tokens, a == b ? ('' + a) : (a + '-' + b));
		} else {
			let p = parse_uint(tok, 1, 65535);
			if (p == null)
				return null;
			push(tokens, '' + p);
		}
	}
	if (!length(tokens))
		return null;
	return length(tokens) == 1 ? tokens[0] : ('{ ' + join(', ', tokens) + ' }');
};

export function parse_dscp(v) {
	if (v == null)
		return null;
	let s = lc(trim('' + v));
	if (s == '')
		return null;
	if (exists(DSCP_MAP, s))
		return DSCP_MAP[s];
	return parse_uint(s, 0, 63);
};

export function parse_hostpol(text) {
	if (text == null)
		return unsupported_hw_block({ entries_used: 0, entries_max: HOSTPOL_MAX_ENTRIES,
			 vmeters_used: 0, vmeters_max: HOSTPOL_MAX_VMETERS, items: [] });

	let result = {
		available: true,
		entries_used: 0,
		entries_max: HOSTPOL_MAX_ENTRIES,
		vmeters_used: 0,
		vmeters_max: HOSTPOL_MAX_VMETERS,
		items: []
	};

	let current = null;
	for (let line in split(text, '\n')) {
		let trimmed = trim(line);
		if (trimmed == '')
			continue;

		let hdr = match(trimmed, /^hostpol:\s*([0-9]+)\/([0-9]+)\s+entries,\s*([0-9]+)\/([0-9]+)\s+vmeters/);
		if (hdr != null) {
			result.entries_used = +hdr[1];
			result.entries_max = +hdr[2];
			result.vmeters_used = +hdr[3];
			result.vmeters_max = +hdr[4];
			continue;
		}

		let m1 = match(trimmed, /^\[\s*([0-9]+)\]\s+([0-9a-fA-F:]{17})\s+ingress=([0-9]+)kbps\s+vm=(-?[0-9]+)\s+pol1=([0-9]+)/);
		if (m1 != null) {
			if (current != null)
				push(result.items, current);
			current = {
				idx: +m1[1],
				mac: lc(m1[2]),
				ingress_kbps: +m1[3],
				ingress_vm: +m1[4],
				ingress_pol1: +m1[5],
				egress_kbps: 0,
				egress_vm: -1,
				egress_pol1: 0,
				rx_bytes: 0,
				tx_bytes: 0,
				last_delta_in: 0,
				last_delta_out: 0
			};
			continue;
		}

		if (current == null)
			continue;

		let m2 = match(trimmed, /^egress=([0-9]+)kbps\s+vm=(-?[0-9]+)\s+pol1=([0-9]+)/);
		if (m2 != null) {
			current.egress_kbps = +m2[1];
			current.egress_vm = +m2[2];
			current.egress_pol1 = +m2[3];
			continue;
		}

		let m3 = match(trimmed, /^rx=([0-9]+)\s+tx=([0-9]+)\s+last_delta=([0-9]+)\/([0-9]+)/);
		if (m3 != null) {
			current.rx_bytes = +m3[1];
			current.tx_bytes = +m3[2];
			current.last_delta_in = +m3[3];
			current.last_delta_out = +m3[4];
			continue;
		}
	}
	if (current != null)
		push(result.items, current);

	return result;
};

export function parse_te_flow(text) {
	if (text == null)
		return unsupported_hw_block();

	let out = {
		available: true,
		dev: null,
		group64_ready: false,
		group_cfg_depth: false,
		flow_slots_used: 0,
		flow_slots_total: 160,
		group_slots_used: 0,
		group_slots_total: 64,
		pie_wred_port_en: [],
		wred_port_active: false,
		wred_hw_en: false,
		wred_ecn_hw_en: false,
		wred_mark_ecn_en: false,
		arb_ip_ecn_en: false,
		wred_ctrl: null,
		wred_afgs: [],
		te_pm: null,
		l3_glb_ctrl: null,
		flow_policers: [],
		group_policers: [],
		wred_queues: [],
		dos_enabled: false,
		dos_flood_l3: 0,
		dos_flood_l2: 0
	};

	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == '')
			continue;
		if (substr(s, 0, 5) == 'flow[') {
			let fidx = match(s, /^flow\[\s*([0-9]+)\]/);
			if (fidx != null && +fidx[1] < 160) {
				let fm = match(s, /^flow\[\s*([0-9]+)\]\s+cir=([0-9]+)kbps\s+pir=([0-9]+)kbps\s+cbs=([0-9]+)\s+pbs=([0-9]+)/);
				if (fm != null) {
					push(out.flow_policers, {
						slot: +fm[1],
						cir_kbps: +fm[2],
						pir_kbps: +fm[3],
						cbs: +fm[4],
						pbs: +fm[5]
					});
				}
			}
			continue;
		}
		if (substr(s, 0, 9) == 'wred-sel[') {
			let wm = match(s, /^wred-sel\[\s*([0-9]+)\]\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+fields=([0-9,]+)/);
			if (wm != null) {
				push(out.wred_queues, {
					queue: +wm[1],
					w0: wm[2],
					w1: wm[3],
					fields: map(split(wm[4], ','), (v) => +v)
				});
			}
			continue;
		}
		if (substr(s, 0, 6) == 'group[') {
			let gp = match(s, /^group\[\s*([0-9]+)\]\s+cir=([0-9]+)kbps\s+pir=([0-9]+)kbps\s+cbs=([0-9]+)\s+pbs=([0-9]+)/);
			if (gp != null) {
				push(out.group_policers, {
					slot: +gp[1],
					group: +gp[1],
					cir_kbps: +gp[2],
					pir_kbps: +gp[3],
					cbs: +gp[4],
					pbs: +gp[5]
				});
			}
			continue;
		}
		if (substr(s, 0, 8) == 'te_flow:') {
			let dm = match(s, /^te_flow:\s*dev=(\S+)/);
			if (dm != null)
				out.dev = dm[1];
			continue;
		}
		if (substr(s, 0, 14) == 'group64_ready=') {
			let gm = match(s, /^group64_ready=([01])\s+group_cfg_depth=([01])/);
			if (gm != null) {
				out.group64_ready = (gm[1] == '1');
				out.group_cfg_depth = (gm[2] == '1');
			}
			continue;
		}
		if (substr(s, 0, 11) == 'flow_slots=') {
			let sm = match(s, /^flow_slots=([0-9]+)\/([0-9]+)\s+group_slots=([0-9]+)\/([0-9]+)/);
			if (sm != null) {
				let raw_used = +sm[1];
				let raw_total = +sm[2];
				/* Kernel flow_slots bitmap (256 bits) pre-allocates 96 slots (160..255) for Host Policing. */
				if (raw_total == 256 && raw_used >= 96) {
					out.flow_slots_used = raw_used - 96;
					out.flow_slots_total = 160;
				} else {
					out.flow_slots_used = raw_used;
					out.flow_slots_total = raw_total;
				}
				out.group_slots_used = +sm[3];
				out.group_slots_total = +sm[4];
			}
			continue;
		}
		if (substr(s, 0, 17) == 'pie_wred_port_en=') {
			let pw = match(s, /^pie_wred_port_en=\s*(.+)$/);
			if (pw != null) {
				out.pie_wred_port_en = split(trim(pw[1]), /\s+/);
				out.wred_port_active = false;
				for (let w in out.pie_wred_port_en) {
					if (w != '00000000')
						out.wred_port_active = true;
				}
			}
			continue;
		}
		if (substr(s, 0, 12) == 'l3_glb_ctrl=') {
			let gc = match(s, /^l3_glb_ctrl=(0x[0-9a-fA-F]+)\s+\(wred_en=([01])(\s+pie_sel=([01]))?\s+ecn=([01])\)/);
			if (gc != null) {
				out.l3_glb_ctrl = gc[1];
				out.wred_hw_en = (gc[2] == '1');
				out.pie_sel = (gc[4] == '1');
				out.wred_ecn_hw_en = (gc[5] == '1');
			}
			continue;
		}
		if (substr(s, 0, 10) == 'wred_ctrl=') {
			let wc = match(s, /^wred_ctrl=(0x[0-9a-fA-F]+)\s+\(fast_decay=([01])\s+weight=([0-9]+)\s+sel_worst=([01])\s+mark_ecn=([01])\s+arb_ecn=([01])\)/);
			if (wc != null) {
				out.wred_ctrl = wc[1];
				out.wred_fast_decay = (wc[2] == '1');
				out.wred_afgs_weight = +wc[3];
				out.wred_sel_worst = (wc[4] == '1');
				out.wred_mark_ecn_en = (wc[5] == '1');
				out.arb_ip_ecn_en = (wc[6] == '1');
			}
			continue;
		}
		if (substr(s, 0, 6) == 'te_pm:') {
			let pm = match(s, /^te_pm:\s*pkts=([0-9]+)\s+pol_drop=([0-9]+)\s+tail_drop=([0-9]+)\s+wred_y_drop=([0-9]+)\s+wred_g_drop=([0-9]+)\s+ce_mark=([0-9]+)/);
			if (pm != null) {
				out.te_pm = {
					pkts: +pm[1],
					pol_drop: +pm[2],
					tail_drop: +pm[3],
					wred_y_drop: +pm[4],
					wred_g_drop: +pm[5],
					ce_mark: +pm[6]
				};
			}
			continue;
		}
		if (substr(s, 0, 10) == 'wred_afgs=') {
			let af = match(s, /^wred_afgs=\s*(.+)$/);
			if (af != null)
				out.wred_afgs = split(trim(af[1]), /\s+/);
			continue;
		}
		if (substr(s, 0, 12) == 'dos_enabled=') {
			let dosm = match(s, /^dos_enabled=([01])\s+dos_flood_l3=([0-9]+)\s+dos_flood_l2=([0-9]+)/);
			if (dosm != null) {
				out.dos_enabled = (dosm[1] == '1');
				out.dos_flood_l3 = +dosm[2];
				out.dos_flood_l2 = +dosm[3];
			}
		}
	}

	return out;
};

export function parse_dos(text) {
	if (text == null)
		return unsupported_hw_block();

	let out = {
		available: true,
		l3_flood_raw: null,
		l3_flood_count: 0,
		l2_flood_raw: null,
		l2_flood_count: 0,
		l3_type_en: null,
		l2_type_en: null,
		l3_port_mask: null,
		l2_port_mask: null,
		types: []
	};

	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == '')
			continue;
		if (substr(s, 0, 1) == '[') {
			let tm = match(s, /^\[\s*([0-9]+)\]\s+([^ \t]+)\s+l3_en=([01])\s+l3_pol=([^ \t]+)(\s+l3_th=([^ \t]+))?\s+l2_en=([01])(\s+l2_th=([^ \t]+))?(\s+l3_act=([^ \t]+)\s+l2_act=([^ \t]+))?/);
			if (tm != null) {
				push(out.types, {
					idx: +tm[1],
					name: tm[2],
					l3_en: (tm[3] == '1'),
					l3_pol: tm[4],
					l3_th: tm[6] || null,
					l2_en: (tm[7] == '1'),
					l2_th: tm[9] || null,
					l3_act: tm[11] || 'drop',
					l2_act: tm[12] || 'drop'
				});
			}
			continue;
		}
		if (substr(s, 0, 9) == 'l3_flood=') {
			let l3f = match(s, /^l3_flood=([^ \t]+)\s+count=([0-9]+)/);
			if (l3f != null) {
				out.l3_flood_raw = l3f[1];
				out.l3_flood_count = +l3f[2];
			}
			continue;
		}
		if (substr(s, 0, 9) == 'l2_flood=') {
			let l2f = match(s, /^l2_flood=([^ \t]+)\s+count=([0-9]+)/);
			if (l2f != null) {
				out.l2_flood_raw = l2f[1];
				out.l2_flood_count = +l2f[2];
			}
			continue;
		}
		if (substr(s, 0, 11) == 'l3_type_en=') {
			let te = match(s, /^l3_type_en=([^ \t]+)\s+l2_type_en=([^ \t]+)/);
			if (te != null) {
				out.l3_type_en = te[1];
				out.l2_type_en = te[2];
			}
			continue;
		}
		if (substr(s, 0, 13) == 'l3_port_mask=') {
			let pm = match(s, /^l3_port_mask=([^ \t]+)\s+l2_port_mask=([^ \t]+)/);
			if (pm != null) {
				out.l3_port_mask = pm[1];
				out.l2_port_mask = pm[2];
			}
		}
	}

	return out;
};

/* --- Unified Weekly / Time-Window Schedule Engine (Shared by App Limit & Host Rules) --- */
const SCHED_DAY_MAP = {
	'1': 1, 'mon': 1, 'monday': 1,
	'2': 2, 'tue': 2, 'tuesday': 2,
	'3': 3, 'wed': 3, 'wednesday': 3,
	'4': 4, 'thu': 4, 'thursday': 4,
	'5': 5, 'fri': 5, 'friday': 5,
	'6': 6, 'sat': 6, 'saturday': 6,
	'7': 7, '0': 7, 'sun': 7, 'sunday': 7
};

export function parse_schedule_time(raw) {
	if (raw == null)
		return null;
	let s = trim('' + raw);
	let m = match(s, /^([0-9]{1,2}):([0-9]{2})$/);
	if (m == null)
		return null;
	let h = +m[1];
	let mn = +m[2];
	if (h < 0 || h > 23 || mn < 0 || mn > 59)
		return null;
	return {
		text: sprintf('%02d:%02d', h, mn),
		minutes: h * 60 + mn
	};
};

export function parse_schedule_days(raw) {
	let seen = {};
	let days = [];
	let mask = 0;
	let toks = (type(raw) == 'array')
		? raw
		: split(trim('' + (raw ?? '')), /[[:space:],;]+/);
	for (let t in toks) {
		let k = lc(trim('' + (t ?? '')));
		if (k == '')
			continue;
		if (exists(SCHED_DAY_MAP, k)) {
			let d = SCHED_DAY_MAP[k];
			if (!exists(seen, '' + d)) {
				seen['' + d] = true;
				push(days, d);
				mask |= (1 << d);
			}
		}
	}
	sort(days, (a, b) => a - b);
	return {
		days,
		mask,
		text: join(',', map(days, (d) => '' + d))
	};
};

export function normalize_schedule(sec) {
	sec = sec || {};
	let enabled = is_truthy(sec.schedule_enabled ?? '0');
	let raw_days = sec.schedule_days;
	let parsed_days = (raw_days != null && trim('' + raw_days) != '')
		? parse_schedule_days(raw_days)
		: parse_schedule_days('1,2,3,4,5,6,7');
	let st = parse_schedule_time(sec.schedule_start ?? '22:00');
	let en = parse_schedule_time(sec.schedule_end ?? '07:00');
	let valid = !enabled || (length(parsed_days.days) > 0 && st != null && en != null);
	let start_t = st || { text: '22:00', minutes: 22 * 60 };
	let end_t = en || { text: '07:00', minutes: 7 * 60 };
	return {
		enabled,
		days: parsed_days.days,
		days_mask: parsed_days.mask,
		days_text: parsed_days.text || '1,2,3,4,5,6,7',
		start: start_t.text,
		end: end_t.text,
		start_min: start_t.minutes,
		end_min: end_t.minutes,
		overnight: start_t.minutes > end_t.minutes,
		all_day: start_t.minutes == end_t.minutes,
		valid
	};
};

export function validate_schedule_input(args) {
	args = args || {};
	let enabled = is_truthy(args.schedule_enabled ?? '0');
	if (!enabled) {
		return {
			ok: true,
			schedule: {
				enabled: false,
				days: [1, 2, 3, 4, 5, 6, 7],
				days_mask: 0xfe,
				days_text: '1,2,3,4,5,6,7',
				start: '22:00',
				end: '07:00',
				start_min: 22 * 60,
				end_min: 7 * 60,
				overnight: true,
				all_day: false,
				valid: true
			}
		};
	}
	let d = parse_schedule_days(args.schedule_days ?? '');
	if (length(d.days) == 0)
		return { ok: false, error: 'Please select at least one day of the week for the schedule' };
	let st = parse_schedule_time(args.schedule_start);
	let en = parse_schedule_time(args.schedule_end);
	if (st == null || en == null)
		return { ok: false, error: 'Schedule start and end times must be in HH:MM format (00:00-23:59)' };
	return {
		ok: true,
		schedule: {
			enabled: true,
			days: d.days,
			days_mask: d.mask,
			days_text: d.text,
			start: st.text,
			end: en.text,
			start_min: st.minutes,
			end_min: en.minutes,
			overnight: st.minutes > en.minutes,
			all_day: st.minutes == en.minutes,
			valid: true
		}
	};
};

export function is_schedule_active(sched, now_tm) {
	if (!sched || !sched.enabled)
		return true;
	if (!sched.valid || !sched.days_mask)
		return false;
	let tm = now_tm || localtime();
	if (!tm)
		return true;
	let today = (tm.iso_wday != null) ? tm.iso_wday : ((tm.wday == 0) ? 7 : tm.wday);
	let yesterday = (today == 1) ? 7 : (today - 1);
	let now_min = ((tm.hour || 0) * 60) + (tm.min || 0);
	if (sched.start_min == sched.end_min)
		return !!(sched.days_mask & (1 << today));
	if (sched.start_min < sched.end_min)
		return !!(sched.days_mask & (1 << today)) && now_min >= sched.start_min && now_min < sched.end_min;
	/* Overnight cross-midnight window (e.g. 22:00 -> 07:00):
	 *   >= start_min checks today's day mask; < end_min checks yesterday's day mask. */
	if (now_min >= sched.start_min)
		return !!(sched.days_mask & (1 << today));
	if (now_min < sched.end_min)
		return !!(sched.days_mask & (1 << yesterday));
	return false;
};

export function has_any_scheduled_rules(app_limits, hosts) {
	for (let s in (app_limits || [])) {
		if (is_truthy(s.enabled ?? '1') && is_truthy(s.schedule_enabled ?? '0'))
			return true;
	}
	for (let s in (hosts || [])) {
		if (is_truthy(s.enabled ?? '1') && is_truthy(s.schedule_enabled ?? '0'))
			return true;
	}
	return false;
};

export function compute_schedule_fingerprint(enabled, app_limits, hosts, now_tm) {
	if (!enabled)
		return { app_sig: 'off', host_sig: 'off' };
	let tm = now_tm || localtime();
	let ap = [];
	for (let i = 0; i < length(app_limits || []); i++) {
		let s = app_limits[i];
		if (!is_truthy(s.enabled ?? '1'))
			continue;
		let sc = normalize_schedule(s);
		if (!sc.enabled)
			continue;
		let act = is_schedule_active(sc, tm) ? '1' : '0';
		push(ap, `${s['.name'] || i}:${act}`);
	}
	let hp = [];
	for (let i = 0; i < length(hosts || []); i++) {
		let s = hosts[i];
		if (!is_truthy(s.enabled ?? '1'))
			continue;
		let sc = normalize_schedule(s);
		if (!sc.enabled)
			continue;
		let act = is_schedule_active(sc, tm) ? '1' : '0';
		push(hp, `${s['.name'] || i}:${trim('' + (s.action ?? 'limit'))}:${act}`);
	}
	return {
		app_sig: join('|', ap),
		host_sig: join('|', hp)
	};
};

export function normalize_host_rule(sec, now_tm) {
	sec = sec || {};
	let id = trim('' + (sec['.name'] ?? sec.id ?? ''));
	let enabled = is_truthy(sec.enabled ?? '1');
	let mac = normalize_mac(sec.mac) || '';
	let name = trim(replace('' + (sec.name ?? ''), /[[:cntrl:]]+/g, ' '));
	let action = trim('' + (sec.action ?? 'limit')) == 'block' ? 'block' : 'limit';
	let ingress_kbps = action == 'block' ? 0 : (parse_uint(sec.ingress_kbps ?? '0', 0, HOSTPOL_RATE_MAX_KBPS) ?? 0);
	let egress_kbps = action == 'block' ? 0 : (parse_uint(sec.egress_kbps ?? '0', 0, HOSTPOL_RATE_MAX_KBPS) ?? 0);
	let schedule = normalize_schedule(sec);
	let schedule_active = is_schedule_active(schedule, now_tm);
	let effective_active = enabled && schedule_active;
	return {
		id,
		enabled,
		name,
		mac,
		action,
		ingress_kbps,
		egress_kbps,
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
 * Validate and normalize active rate-limit UCI 'host' entries for per-host policing.
 * Skips disabled entries, silent-block entries (action='block'), and scheduled entries
 * currently outside their active time window.
 * Enforces capacity caps (128 MAC slots, 128 bidirectional host-limit slots) and unique MACs.
 */
export function build_host_desired(sections, now_tm) {
	let desired = {};
	let ordered = [];
	let warnings = [];
	let vmeters = 0;

	for (let sec in (sections || [])) {
		if (!is_truthy(sec.enabled ?? '1'))
			continue;
		let action = trim('' + (sec.action ?? 'limit')) == 'block' ? 'block' : 'limit';
		if (action == 'block')
			continue;
		let sched = normalize_schedule(sec);
		if (!is_schedule_active(sched, now_tm))
			continue;
		let mac = normalize_mac(sec.mac);
		if (mac == null) {
			push(warnings, `Host rule '${sec['.name'] || '?'}' skipped: invalid unicast MAC '${sec.mac || ''}'`);
			continue;
		}
		if (exists(desired, mac)) {
			push(warnings, `Duplicate Host Policing MAC '${mac}' skipped`);
			continue;
		}
		if (length(ordered) >= HOSTPOL_MAX_ENTRIES) {
			push(warnings, `Host Policing entry limit (${HOSTPOL_MAX_ENTRIES}) exceeded; '${mac}' skipped`);
			continue;
		}
		let ingress_kbps = parse_uint(sec.ingress_kbps ?? '0', 0, HOSTPOL_RATE_MAX_KBPS);
		let egress_kbps = parse_uint(sec.egress_kbps ?? '0', 0, HOSTPOL_RATE_MAX_KBPS);
		if (ingress_kbps == null || egress_kbps == null) {
			push(warnings, `Host '${mac}' skipped: invalid kbps rate`);
			continue;
		}
		let need_vm = (ingress_kbps > 0 || egress_kbps > 0) ? 1 : 0;
		if (vmeters + need_vm > HOSTPOL_MAX_VMETERS) {
			push(warnings, `Host '${mac}' skipped: host rate-limit slot limit (${HOSTPOL_MAX_VMETERS}) exceeded`);
			continue;
		}
		vmeters += need_vm;
		let entry = {
			name: sec['.name'] || mac,
			mac: mac,
			ingress_kbps: ingress_kbps,
			egress_kbps: egress_kbps
		};
		desired[mac] = entry;
		push(ordered, entry);
	}

	return { desired, ordered, warnings, vmeters_used: vmeters };
};

/**
 * Compile active per-device silent-blackhole (action='block') rules into:
 *   1. inet fw4 prerouting -160 chain (drops all upload packets before proxy/routing/offload,
 *      exempting DHCPv4/v6 & ICMPv6 ND so Wi-Fi/LAN link stays connected with zero RST/reject),
 *   2. bridge postrouting chain (drops all return/download frames by ether daddr regardless of IP
 *      rotation, exempting ARP/DHCP/RA-ND),
 *   3. MAC list for instant /proc/airoha_dpi/blocked_macs kernel flow teardown & offload block.
 */
export function build_host_block_plan(enabled, sections, now_tm) {
	let macs = [];
	let by_mac = {};
	let warnings = [];

	if (enabled) {
		for (let sec in (sections || [])) {
			if (!is_truthy(sec.enabled ?? '1'))
				continue;
			if (trim('' + (sec.action ?? 'limit')) != 'block')
				continue;
			let sched = normalize_schedule(sec);
			if (!is_schedule_active(sched, now_tm))
				continue;
			let mac = normalize_mac(sec.mac);
			if (mac == null) {
				push(warnings, `Blocked host rule '${sec['.name'] || '?'}' skipped: invalid unicast MAC '${sec.mac || ''}'`);
				continue;
			}
			if (exists(by_mac, mac))
				continue;
			if (length(macs) >= HOST_BLOCK_MAX_ENTRIES) {
				push(warnings, `Blocked host limit (${HOST_BLOCK_MAX_ENTRIES}) exceeded; '${mac}' skipped`);
				continue;
			}
			by_mac[mac] = { id: sec['.name'] || mac, mac, name: trim('' + (sec.name ?? '')) };
			push(macs, mac);
		}
	}

	if (length(macs) == 0) {
		return {
			macs,
			by_mac,
			count: 0,
			warnings,
			inet_chain: '',
			bridge_table: ''
		};
	}

	let mac_expr = length(macs) == 1 ? macs[0] : ('{ ' + join(', ', macs) + ' }');
	let inet_lines = [
		'\tchain airoha_qos_host_block {',
		'\t\ttype filter hook prerouting priority -160; policy accept;',
		`\t\tether saddr ${mac_expr} udp sport 68 udp dport 67 return`,
		`\t\tether saddr ${mac_expr} udp sport 546 udp dport 547 return`,
		`\t\tether saddr ${mac_expr} icmpv6 type { nd-router-solicit, nd-neighbor-solicit, nd-neighbor-advert } return`
	];
	let br_lines = [
		'table bridge airoha_qos_br {',
		'\tchain host_block_egress {',
		'\t\ttype filter hook postrouting priority 0; policy accept;',
		'\t\tether type arp return',
		`\t\tether daddr ${mac_expr} ether type ip udp sport 67 udp dport 68 return`,
		`\t\tether daddr ${mac_expr} ether type ip6 udp sport 547 udp dport 546 return`,
		`\t\tether daddr ${mac_expr} ether type ip6 icmpv6 type { nd-router-advert, nd-neighbor-solicit, nd-neighbor-advert } return`
	];
	for (let m in macs) {
		push(inet_lines, `\t\tether saddr ${m} counter drop comment "airoha-qos:__host_blk_rx_${m}"`);
		push(br_lines, `\t\tether daddr ${m} counter drop comment "airoha-qos:__host_blk_tx_${m}"`);
	}
	push(inet_lines, '\t}');
	push(br_lines, '\t}');
	push(br_lines, '}');

	return {
		macs,
		by_mac,
		count: length(macs),
		warnings,
		inet_chain: join('\n', inet_lines) + '\n',
		bridge_table: join('\n', br_lines) + '\n'
	};
};

export function parse_host_block_counters(inet_txt, bridge_txt, dpi_bmac_txt) {
	let by_mac = {};
	let ensure = (m) => {
		if (!exists(by_mac, m)) {
			by_mac[m] = {
				mac: m,
				rx_pkts: 0, rx_bytes: 0,
				tx_pkts: 0, tx_bytes: 0,
				dpi_pkts: 0, dpi_bytes: 0,
				total_pkts: 0, total_bytes: 0
			};
		}
		return by_mac[m];
	};

	for (let line in split(inet_txt || '', '\n')) {
		let m = match(line, /counter packets ([0-9]+) bytes ([0-9]+).*comment "airoha-qos:__host_blk_rx_([0-9a-fA-F:]{17})"/);
		if (m != null) {
			let rec = ensure(lc(m[3]));
			rec.rx_pkts += +m[1];
			rec.rx_bytes += +m[2];
		}
	}
	for (let line in split(bridge_txt || '', '\n')) {
		let m = match(line, /counter packets ([0-9]+) bytes ([0-9]+).*comment "airoha-qos:__host_blk_tx_([0-9a-fA-F:]{17})"/);
		if (m != null) {
			let rec = ensure(lc(m[3]));
			rec.tx_pkts += +m[1];
			rec.tx_bytes += +m[2];
		}
	}
	for (let line in split(dpi_bmac_txt || '', '\n')) {
		let s = trim(line);
		if (s == '') continue;
		let f = split(s, '\t');
		if (length(f) >= 3) {
			let mac = normalize_mac(f[0]);
			if (mac != null) {
				let rec = ensure(mac);
				rec.dpi_pkts += +(f[1] || 0);
				rec.dpi_bytes += +(f[2] || 0);
			}
		}
	}

	let total_pkts = 0, total_bytes = 0;
	for (let k in keys(by_mac)) {
		let r = by_mac[k];
		r.total_pkts = r.rx_pkts + r.tx_pkts + r.dpi_pkts;
		r.total_bytes = r.rx_bytes + r.tx_bytes + r.dpi_bytes;
		total_pkts += r.total_pkts;
		total_bytes += r.total_bytes;
	}
	return { by_mac, total_pkts, total_bytes };
};

/**
 * Compute minimal hostpol write commands (deletes before adds to avoid stale rates
 * or transient host-limit slot exhaustion).
 */
export function diff_hostpol_commands(current_items, desired_map, desired_ordered) {
	let cur_map = {};
	let cmds = [];

	for (let item in current_items)
		cur_map[item.mac] = item;

	for (let item in current_items) {
		let want = desired_map[item.mac];
		if (want == null ||
		    want.ingress_kbps != item.ingress_kbps ||
		    want.egress_kbps != item.egress_kbps) {
			push(cmds, `del ${item.mac}`);
			delete cur_map[item.mac];
		}
	}

	for (let want in desired_ordered) {
		if (!exists(cur_map, want.mac))
			push(cmds, `add ${want.mac} ${want.ingress_kbps} ${want.egress_kbps}`);
	}

	return cmds;
};

export function sanitize_comment(text) {
	let raw = '' + (text ?? '');
	let clean = replace(raw, /[^a-zA-Z0-9_.:-]/g, '_');
	return substr(clean != '' ? clean : 'rule', 0, 48);
};

export function normalize_domain(raw) {
	if (raw == null)
		return null;
	let s = lc(trim('' + raw));
	if (s == '' || index(s, '\x00') >= 0 || match(s, /[[:cntrl:]]/))
		return null;
	if (index(s, ',') >= 0) {
		let rule_m = match(s, /^(domain-suffix|domain|host-suffix|host)\s*,\s*([^, \t\r\n#]+)/);
		if (rule_m != null)
			s = trim(rule_m[2]);
	}
	if (index(s, '://') >= 0)
		s = replace(s, /^[a-z][a-z0-9+.-]*:\/\//, '');
	let slash = index(s, '/');
	if (slash >= 0)
		s = substr(s, 0, slash);
	let colon = index(s, ':');
	if (colon >= 0)
		s = substr(s, 0, colon);
	let c0 = substr(s, 0, 1);
	if (c0 == '+' || c0 == '*' || c0 == '.')
		s = replace(s, /^(\+\.|\*\.|\.+)/, '');
	if (substr(s, -1) == '.')
		s = replace(s, /\.+$/, '');
	let slen = length(s);
	if (slen < 3 || slen > 253 || index(s, '.') < 0 || index(s, '..') >= 0)
		return null;
	if (!match(s, DOMAIN_CHARS_RE))
		return null;
	let labels = split(s, '.');
	if (length(labels) < 2)
		return null;
	for (let lbl in labels) {
		let l = length(lbl);
		if (l < 1 || l > 63 || substr(lbl, 0, 1) == '-' || substr(lbl, -1) == '-')
			return null;
	}
	return s;
};

export function normalize_port_list(raw) {
	let items = [];
	if (raw == null)
		return { ports: [], invalid: [] };
	if (type(raw) == 'array') {
		for (let el in raw) {
			for (let tok in split('' + el, /[,; \t\r\n]+/)) {
				let t = trim(tok);
				if (t != '')
					push(items, t);
			}
		}
	} else {
		for (let tok in split('' + raw, /[,; \t\r\n]+/)) {
			let t = trim(tok);
			if (t != '')
				push(items, t);
		}
	}
	let seen = {};
	let ports = [];
	let invalid = [];
	for (let tok in items) {
		let rm = match(tok, /^([0-9]+)-([0-9]+)$/);
		if (rm != null) {
			let a = parse_uint(rm[1], 1, 65535);
			let b = parse_uint(rm[2], 1, 65535);
			if (a == null || b == null || a > b) {
				push(invalid, tok);
				continue;
			}
			let norm = (a == b) ? ('' + a) : (a + '-' + b);
			if (!exists(seen, norm)) {
				seen[norm] = true;
				push(ports, norm);
			}
		} else {
			let p = parse_uint(tok, 1, 65535);
			if (p == null) {
				push(invalid, tok);
				continue;
			}
			let norm = '' + p;
			if (!exists(seen, norm)) {
				seen[norm] = true;
				push(ports, norm);
			}
		}
	}
	sort(ports, (a, b) => {
		let na = +(split(a, '-')[0]);
		let nb = +(split(b, '-')[0]);
		return na != nb ? (na - nb) : (a < b ? -1 : (a > b ? 1 : 0));
	});
	return { ports, invalid };
};

function sanitize_app_id(raw) {
	if (raw == null)
		return null;
	let s = trim('' + raw);
	if (s == '')
		return null;
	s = replace(s, /[^a-zA-Z0-9._-]/g, '_');
	s = substr(s, 0, 48);
	return match(s, /^[a-zA-Z0-9][a-zA-Z0-9._-]{0,47}$/) ? s : null;
}

function qos_class_for_cat(cat_id) {
	if (cat_id == 'mobile_game' || cat_id == 'pc_game' || cat_id == 'voice_meeting')
		return 1;
	if (cat_id == 'download_bulk')
		return 4;
	if (cat_id == 'video_live')
		return 3;
	return 2;
}

function normalize_domain_list(raw) {
	let items = [];
	if (raw == null)
		return { domains: [], invalid: [] };
	if (type(raw) == 'array') {
		for (let el in raw) {
			let s = trim('' + el);
			if (s != '')
				push(items, s);
		}
	} else {
		for (let line in split('' + raw, /[\r\n;]+/)) {
			let trimmed = trim(line);
			if (trimmed == '' || substr(trimmed, 0, 1) == '#')
				continue;
			if (match(lc(trimmed), /^(domain-suffix|domain|host-suffix|host)\s*,/)) {
				push(items, trimmed);
			} else {
				for (let tok in split(trimmed, /[, \t]+/)) {
					let t = trim(tok);
					if (t != '')
						push(items, t);
				}
			}
		}
	}
	let seen = {};
	let domains = [];
	let invalid = [];
	for (let item in items) {
		let d = normalize_domain(item);
		if (d == null) {
			push(invalid, item);
			continue;
		}
		if (!exists(seen, d)) {
			seen[d] = true;
			push(domains, d);
		}
	}
	sort(domains);
	return { domains, invalid };
}

function build_category_map(base_categories) {
	let list = [];
	let by_id = {};
	for (let c in (base_categories || [])) {
		if (type(c) != 'object' || !c.id)
			continue;
		let cid = '' + c.id;
		let copy = {
			id: cid,
			name: '' + (c.name || cid),
			default_cos: parse_uint(c.default_cos, 0, COS_MAX) ?? 5,
			desc: '' + (c.desc || ''),
			count: 0
		};
		by_id[cid] = copy;
		push(list, copy);
	}
	for (let def in DEFAULT_APP_CATEGORIES) {
		if (!exists(by_id, def.id)) {
			let copy = {
				id: def.id,
				name: def.name,
				default_cos: def.default_cos,
				desc: def.desc,
				count: 0
			};
			by_id[def.id] = copy;
			push(list, copy);
		}
	}
	return { list, by_id };
}

export function rebuild_catalog_doc(base_catalog, apps_list, meta) {
	meta = meta || {};
	let cat_info = build_category_map(base_catalog ? base_catalog.categories : []);
	let cleaned = [];
	let seen_id = {};

	for (let app in (apps_list || [])) {
		if (type(app) != 'object' || !app.id)
			continue;
		let id = '' + app.id;
		if (exists(seen_id, id))
			continue;
		seen_id[id] = true;
		let cat = '' + (app.cat || 'custom');
		if (!exists(cat_info.by_id, cat)) {
			let extra = { id: cat, name: cat, default_cos: 5, desc: '', count: 0 };
			cat_info.by_id[cat] = extra;
			push(cat_info.list, extra);
		}
		cat_info.by_id[cat].count++;
		let entry = {
			id,
			name: '' + (app.name || id),
			cat,
			qos_class: parse_uint(app.qos_class, 1, 4) ?? qos_class_for_cat(cat)
		};
		if (length(app.domains || []) > 0)
			entry.domains = app.domains;
		if (length(app.tcp || []) > 0)
			entry.tcp = app.tcp;
		if (length(app.udp || []) > 0)
			entry.udp = app.udp;
		push(cleaned, entry);
	}

	sort(cleaned, (a, b) => {
		if (a.cat != b.cat)
			return a.cat < b.cat ? -1 : 1;
		return a.id < b.id ? -1 : (a.id > b.id ? 1 : 0);
	});

	let out_cats = [];
	for (let c in cat_info.list) {
		if (c.count > 0 || c.id != 'custom')
			push(out_cats, c);
	}
	if (exists(cat_info.by_id, 'custom') && cat_info.by_id['custom'].count == 0)
		push(out_cats, cat_info.by_id['custom']);

	return {
		version: '' + (meta.version || (base_catalog && base_catalog.version) || 'custom-v1'),
		source: '' + (meta.source || (base_catalog && base_catalog.source) || 'Airoha AN7581 Custom App Signature Catalog'),
		categories: out_cats,
		apps: cleaned
	};
};

export function load_app_catalog(path) {
	let target = path || getenv('AIROHA_APP_CATALOG');
	let custom = false;
	if (!target) {
		let custom_path = app_catalog_custom_path();
		let st = stat(custom_path);
		if (st != null && st.size > 0) {
			target = custom_path;
			custom = true;
		} else {
			target = APP_CATALOG_PATH;
		}
	}
	let empty = { version: '', source: '', custom, path: target, categories: [], apps: [], by_id: {}, by_cat: {} };
	let raw = readfile(target);
	if (raw == null || raw == '')
		return empty;
	let parsed;
	try { parsed = json(raw); }
	catch (e) { return empty; }
	if (type(parsed) != 'object' || type(parsed.apps) != 'array')
		return empty;

	let cat_info = build_category_map(type(parsed.categories) == 'array' ? parsed.categories : []);
	let by_id = {};
	let by_cat = {};
	let apps = [];
	for (let app in parsed.apps) {
		if (type(app) != 'object' || !app.id)
			continue;
		let id = '' + app.id;
		let cat = '' + (app.cat || 'custom');
		if (!exists(cat_info.by_id, cat)) {
			let extra = { id: cat, name: cat, default_cos: 5, desc: '', count: 0 };
			cat_info.by_id[cat] = extra;
			push(cat_info.list, extra);
		}
		cat_info.by_id[cat].count++;
		by_id[id] = app;
		if (!exists(by_cat, cat))
			by_cat[cat] = [];
		push(by_cat[cat], app);
		push(apps, app);
	}

	let categories = [];
	for (let c in cat_info.list) {
		if (c.count > 0 || c.id != 'custom')
			push(categories, c);
	}
	if (exists(cat_info.by_id, 'custom') && cat_info.by_id['custom'].count == 0)
		push(categories, cat_info.by_id['custom']);

	return {
		version: '' + (parsed.version || ''),
		source: '' + (parsed.source || ''),
		custom,
		path: target,
		categories,
		apps,
		by_id,
		by_cat
	};
};

export function normalize_app_entry(raw, valid_cats, fallback_cat, auto_id_fn) {
	if (type(raw) != 'object')
		return { error: 'Invalid app entry object' };

	let name = trim(replace('' + (raw.name ?? ''), /[[:cntrl:]]/g, ' '));
	if (name == '')
		return { error: 'App name cannot be empty' };
	if (length(name) > 80)
		name = substr(name, 0, 80);

	let cat = trim('' + (raw.cat ?? raw.category ?? fallback_cat ?? 'custom'));
	if (cat == '' || (valid_cats && !exists(valid_cats, cat)))
		cat = (fallback_cat && (!valid_cats || exists(valid_cats, fallback_cat))) ? fallback_cat : 'custom';

	let id = sanitize_app_id(raw.id);
	if (id == null) {
		if (trim('' + (raw.id ?? '')) != '')
			return { error: `Invalid app ID '${raw.id}' (only letters, digits, and ._- are allowed)` };
		id = auto_id_fn ? auto_id_fn(name, cat) : ('custom_' + substr(replace(lc(name), /[^a-z0-9]+/g, '_'), 0, 24));
		id = sanitize_app_id(id) || 'custom_app';
	}

	let dom_res = normalize_domain_list(raw.domains);
	let tcp_res = normalize_port_list(raw.tcp);
	let udp_res = normalize_port_list(raw.udp);

	let warnings = [];
	if (length(dom_res.invalid) > 0)
		push(warnings, `App "${name}": ignored invalid domains: ${join(', ', slice(dom_res.invalid, 0, 5))}`);
	if (length(tcp_res.invalid) > 0)
		push(warnings, `App "${name}": ignored invalid TCP ports: ${join(', ', slice(tcp_res.invalid, 0, 5))}`);
	if (length(udp_res.invalid) > 0)
		push(warnings, `App "${name}": ignored invalid UDP ports: ${join(', ', slice(udp_res.invalid, 0, 5))}`);

	if (!length(dom_res.domains) && !length(tcp_res.ports) && !length(udp_res.ports))
		return { error: `App "${name}" requires at least 1 valid domain or 1 valid TCP/UDP port` };

	let entry = {
		id,
		name,
		cat,
		qos_class: parse_uint(raw.qos_class, 1, 4) ?? qos_class_for_cat(cat)
	};
	if (length(dom_res.domains) > 0)
		entry.domains = dom_res.domains;
	if (length(tcp_res.ports) > 0)
		entry.tcp = tcp_res.ports;
	if (length(udp_res.ports) > 0)
		entry.udp = udp_res.ports;

	return { entry, warnings };
};

function make_id_allocator(existing_ids) {
	let used = {};
	for (let k in keys(existing_ids || {}))
		used[k] = true;
	let seq = 1;
	return function(name, cat) {
		let slug = replace(lc('' + (name || '')), /[^a-z0-9]+/g, '_');
		slug = replace(slug, /^_+|_+$/g, '');
		if (length(slug) > 20)
			slug = substr(slug, 0, 20);
		if (slug != '' && !exists(used, 'c_' + slug)) {
			let cid = 'c_' + slug;
			used[cid] = true;
			return cid;
		}
		while (true) {
			let cid = sprintf('c_%04d', seq++);
			if (!exists(used, cid)) {
				used[cid] = true;
				return cid;
			}
		}
	};
}

export function upsert_catalog_app(catalog, app_input, orig_id) {
	catalog = catalog || { categories: [], apps: [], by_id: {} };
	let cat_info = build_category_map(catalog.categories);
	let existing_ids = {};
	for (let a in (catalog.apps || [])) {
		if (a && a.id)
			existing_ids['' + a.id] = true;
	}
	let alloc_id = make_id_allocator(existing_ids);
	let res = normalize_app_entry(app_input, cat_info.by_id, 'custom', alloc_id);
	if (res.error)
		return { ok: false, error: res.error };

	let entry = res.entry;
	let old_id = trim('' + (orig_id ?? ''));
	if (old_id != '' && old_id != entry.id && exists(existing_ids, entry.id))
		return { ok: false, error: `App ID '${entry.id}' already exists; please choose a different ID` };

	let next_apps = [];
	let updated = false;
	for (let a in (catalog.apps || [])) {
		if (!a || !a.id)
			continue;
		let aid = '' + a.id;
		if ((old_id != '' && aid == old_id) || (old_id == '' && aid == entry.id)) {
			push(next_apps, entry);
			updated = true;
		} else {
			push(next_apps, a);
		}
	}
	if (!updated) {
		if (length(next_apps) >= APP_CATALOG_MAX_APPS)
			return { ok: false, error: `Catalog app limit (${APP_CATALOG_MAX_APPS}) reached` };
		push(next_apps, entry);
	}

	let doc = rebuild_catalog_doc(catalog, next_apps, {
		version: (catalog.version || 'custom')
	});
	return {
		ok: true,
		updated,
		entry,
		warnings: res.warnings || [],
		catalog_doc: doc
	};
};

export function delete_catalog_app(catalog, app_id) {
	catalog = catalog || { categories: [], apps: [] };
	let target = trim('' + (app_id ?? ''));
	if (target == '')
		return { ok: false, error: 'No app ID specified for deletion' };
	let next_apps = [];
	let removed = false;
	for (let a in (catalog.apps || [])) {
		if (a && ('' + a.id) == target) {
			removed = true;
			continue;
		}
		push(next_apps, a);
	}
	if (!removed)
		return { ok: false, error: `App ID '${target}' not found` };
	let doc = rebuild_catalog_doc(catalog, next_apps);
	return { ok: true, removed_id: target, catalog_doc: doc };
};

function merge_unique_sorted(a, b, is_port) {
	let seen = {};
	let out = [];
	for (let arr in [a || [], b || []]) {
		for (let item in arr) {
			let s = '' + item;
			if (!exists(seen, s)) {
				seen[s] = true;
				push(out, s);
			}
		}
	}
	if (is_port) {
		sort(out, (x, y) => {
			let nx = +(split(x, '-')[0]);
			let ny = +(split(y, '-')[0]);
			return nx != ny ? (nx - ny) : (x < y ? -1 : (x > y ? 1 : 0));
		});
	} else {
		sort(out);
	}
	return out;
}

/* ucode's index() starts at the beginning of its input. Consume each block. */
export function split_oaf_blocks(text) {
	let blocks = [];
	while (length(text)) {
		let start = index(text, '[');
		if (start < 0)
			break;
		text = substr(text, start + 1);
		let end = index(text, ']');
		if (end < 0)
			return { blocks, unclosed: true };
		push(blocks, substr(text, 0, end));
		text = substr(text, end + 1);
	}
	return { blocks, unclosed: false };
};

export function parse_batch_import(payload, opts, existing_catalog) {
	opts = opts || {};
	existing_catalog = existing_catalog || { categories: [], apps: [], by_id: {} };
	let raw = '' + (payload ?? '');
	if (trim(raw) == '')
		return { ok: false, error: 'Import payload is empty' };
	if (length(raw) > 4194304)
		return { ok: false, error: 'Import payload is too large (4 MB limit per import)' };

	let mode = (opts.mode == 'replace') ? 'replace' : 'merge';
	let fmt = opts.format || 'auto';
	let trimmed = trim(raw);
	if (fmt == 'auto') {
		let first = substr(trimmed, 0, 1);
		if (first == '{' || first == '[')
			fmt = 'json';
		else
			fmt = 'lines';
	}

	let cat_info = build_category_map(existing_catalog.categories);
	let default_cat = trim('' + (opts.default_cat ?? 'custom'));
	if (!exists(cat_info.by_id, default_cat))
		default_cat = 'custom';

	let warnings = [];
	let imported_items = [];
	let loose_domains = [];
	let skipped = 0;
	let meta_version = null;

	if (fmt == 'json') {
		let parsed;
		try { parsed = json(trimmed); }
		catch (e) { return { ok: false, error: 'Failed to parse JSON: please check syntax' }; }

		let raw_apps = [];
		if (type(parsed) == 'array') {
			raw_apps = parsed;
		} else if (type(parsed) == 'object') {
			if (type(parsed.categories) == 'array') {
				for (let c in parsed.categories) {
					if (type(c) == 'object' && c.id && !exists(cat_info.by_id, '' + c.id)) {
						let extra = {
							id: '' + c.id,
							name: '' + (c.name || c.id),
							default_cos: parse_uint(c.default_cos, 0, COS_MAX) ?? 5,
							desc: '' + (c.desc || ''),
							count: 0
						};
						cat_info.by_id[extra.id] = extra;
						push(cat_info.list, extra);
					}
				}
			}
			if (parsed.version)
				meta_version = '' + parsed.version;
			if (type(parsed.apps) == 'array')
				raw_apps = parsed.apps;
			else if (parsed.name || parsed.domains || parsed.tcp || parsed.udp)
				raw_apps = [parsed];
			else
				return { ok: false, error: 'No apps array or valid app object found in JSON' };
		} else {
			return { ok: false, error: 'JSON root must be an object or an array of apps' };
		}

		for (let item in raw_apps)
			push(imported_items, item);
	} else if (fmt == 'domains') {
		let dom_res = normalize_domain_list(trimmed);
		loose_domains = dom_res.domains;
		skipped += length(dom_res.invalid);
		for (let bad in slice(dom_res.invalid, 0, 8))
			push(warnings, `Skipped invalid domain: ${bad}`);
	} else {
		let cur_oaf_cat = default_cat;
		let map_oaf_cat = (raw_cls) => {
			let low_c = lc(trim('' + (raw_cls ?? '')));
			if (match(low_c, /voice|meet|call|语音|会议/)) return exists(cat_info.by_id, 'voice_meeting') ? 'voice_meeting' : default_cat;
			if (match(low_c, /remote|远程/)) return exists(cat_info.by_id, 'remote_desk') ? 'remote_desk' : default_cat;
			if (match(low_c, /game|游戏/)) return exists(cat_info.by_id, 'mobile_game') ? 'mobile_game' : default_cat;
			if (match(low_c, /video|stream|live|media|music|视频|直播|音乐/)) return exists(cat_info.by_id, 'video_live') ? 'video_live' : default_cat;
			if (match(low_c, /chat|im|社交|聊天/)) return exists(cat_info.by_id, 'im_chat') ? 'im_chat' : default_cat;
			if (match(low_c, /download|bulk|p2p|cloud|下载|网盘/)) return exists(cat_info.by_id, 'download_bulk') ? 'download_bulk' : default_cat;
			if (match(low_c, /finance|bank|stock|金融|银行/)) return exists(cat_info.by_id, 'finance') ? 'finance' : default_cat;
			if (match(low_c, /learn|edu|教育|学习/)) return exists(cat_info.by_id, 'education') ? 'education' : default_cat;
			return default_cat;
		};
		let is_common_port = (p) => (p == '53' || p == '80' || p == '443' || p == '853');
		let has_rx = (s) => index(s, '*') >= 0 || index(s, '?') >= 0 || index(s, '$') >= 0 || index(s, '(') >= 0 || index(s, '[') >= 0;

		let lines = split(trimmed, /\r?\n/);
		for (let i = 0; i < length(lines); i++) {
			let line = trim(lines[i]);
			if (line == '' || substr(line, 0, 2) == '//')
				continue;
			if (substr(line, 0, 1) == '#') {
				let cm = match(line, /^#\s*class\s+(.+)$/i);
				if (cm != null)
					cur_oaf_cat = map_oaf_cat(cm[1]);
				continue;
			}
			let low = lc(line);
			if (match(low, /^(id\s*[,|\t]\s*)?(cat|category)\s*[,|\t]\s*name\b/))
				continue;

			// OpenAppFilter or Airoha AN7581 native feature.cfg line: <id>[~| |:]<name>:[...]
			let colon_br = index(line, ':[');
			if (colon_br > 0) {
				let clean_ln = replace(line, /\s*(@Q[0-7]|@cos=[0-7])\s*$/i, '');
				clean_ln = replace(clean_ln, /\]\s*(HIDE:[0-9]+|:[0-9:]+)\s*$/i, ']');
				let head = trim(substr(clean_ln, 0, colon_br));
				let rest = trim(substr(clean_ln, colon_br + 1));
				let hm = match(head, /^([^~\s]+)~(.+)$/) ||
					match(head, /^([^:\s]+):(.+)$/) ||
					match(head, /^([0-9a-zA-Z._-]+)\s+(.+)$/);
				let spec = split_oaf_blocks(rest);
				if (hm != null && length(spec.blocks)) {
					let oaf_id = sanitize_app_id('oaf_' + trim(hm[1]));
					let oaf_name = trim(hm[2]);
					let oaf_doms = [], oaf_tcp = [], oaf_udp = [];
					for (let blk in spec.blocks) {
						let is_sc = index(blk, ';') >= 0;
						let subs = is_sc ? split(blk, ',') : [blk];
						for (let sub in subs) {
							let sp = trim(sub);
							if (sp == '') continue;
							let proto_s = '', port_s = '', host_s = '';
							if (is_sc) {
								let sf = split(sp, ';');
								if (trim(sf[7] ?? '') == '1') continue;
								proto_s = lc(trim(sf[0] ?? ''));
								port_s = trim(sf[2] ?? '') != '' ? trim(sf[2] ?? '') : trim(sf[1] ?? '');
								host_s = replace(trim(sf[3] ?? ''), /^\^/, '');
								if (has_rx(host_s)) host_s = '';
							} else {
								let cf = split(sp, ':');
								proto_s = lc(trim(cf[0] ?? ''));
								port_s = trim(cf[1] ?? '');
								host_s = trim(cf[3] ?? '');
							}
							if (host_s != '') {
								for (let dt in split(host_s, /[|,]+/)) {
									let nd = normalize_domain(dt);
									if (nd != null)
										push(oaf_doms, nd);
								}
							}
							if (port_s != '' && port_s != '0' && !is_common_port(port_s)) {
								let pr = normalize_port_list(port_s);
								for (let pt in pr.ports) {
									if (is_common_port(pt)) continue;
									if (proto_s == 'udp') push(oaf_udp, pt);
									else if (proto_s == 'tcp') push(oaf_tcp, pt);
								}
							}
						}
					}
					if (length(oaf_doms) || length(oaf_tcp) || length(oaf_udp)) {
						push(imported_items, {
							id: oaf_id,
							name: oaf_name,
							cat: cur_oaf_cat,
							domains: oaf_doms,
							tcp: oaf_tcp,
							udp: oaf_udp,
							_merge_union: true
						});
					} else {
						skipped++;
					}
					continue;
				}
			}

			// Clash/Surge single-domain rule line
			if (match(low, /^(domain-suffix|domain|host-suffix|host)\s*,/)) {
				let d = normalize_domain(line);
				if (d != null)
					push(loose_domains, d);
				else {
					skipped++;
					if (length(warnings) < 20)
						push(warnings, `Line ${i + 1}: skipped invalid domain rule: ${line}`);
				}
				continue;
			}

			let delim = null;
			if (index(line, '|') >= 0)
				delim = '|';
			else if (index(line, '\t') >= 0)
				delim = '\t';
			else if (index(line, ',') >= 0)
				delim = ',';

			if (delim == null) {
				let d = normalize_domain(line);
				if (d != null)
					push(loose_domains, d);
				else {
					skipped++;
					if (length(warnings) < 20)
						push(warnings, `Line ${i + 1}: unrecognized entry: ${line}`);
				}
				continue;
			}

			let cols = map(split(line, delim), c => trim(c));
			let obj = null;
			if (length(cols) >= 6 || (length(cols) >= 3 && exists(cat_info.by_id, cols[1]) && !exists(cat_info.by_id, cols[0]))) {
				obj = {
					id: cols[0],
					cat: cols[1],
					name: cols[2],
					domains: cols[3] ?? '',
					tcp: cols[4] ?? '',
					udp: cols[5] ?? ''
				};
			} else if (exists(cat_info.by_id, cols[0])) {
				obj = {
					cat: cols[0],
					name: cols[1] ?? '',
					domains: cols[2] ?? '',
					tcp: cols[3] ?? '',
					udp: cols[4] ?? ''
				};
			} else {
				obj = {
					cat: default_cat,
					name: cols[0],
					domains: cols[1] ?? '',
					tcp: cols[2] ?? '',
					udp: cols[3] ?? ''
				};
			}
			push(imported_items, obj);
		}
	}

	let base_apps = (mode == 'replace') ? [] : [...(existing_catalog.apps || [])];
	let by_id = {};
	let by_name_cat = {};
	let by_name_any = {};
	let idx_by_id = {};
	for (let i = 0; i < length(base_apps); i++) {
		let a = base_apps[i];
		if (a && a.id) {
			let aid = '' + a.id;
			by_id[aid] = a;
			idx_by_id[aid] = i;
			let lname = lc('' + (a.name || ''));
			by_name_cat[lc('' + (a.cat || '')) + '\n' + lname] = aid;
			if (lname != '' && !exists(by_name_any, lname))
				by_name_any[lname] = aid;
		}
	}

	let alloc_id = make_id_allocator(by_id);
	let added = 0;
	let updated = 0;

	if (length(loose_domains) > 0) {
		let uniq_doms = merge_unique_sorted(loose_domains, [], false);
		let target_id = trim('' + (opts.target_app_id ?? ''));
		if (mode == 'merge' && target_id != '' && exists(by_id, target_id)) {
			let cur = by_id[target_id];
			let merged = {
				id: cur.id,
				name: cur.name,
				cat: cur.cat,
				qos_class: cur.qos_class,
				domains: merge_unique_sorted(cur.domains, uniq_doms, false)
			};
			if (length(cur.tcp || []) > 0)
				merged.tcp = cur.tcp;
			if (length(cur.udp || []) > 0)
				merged.udp = cur.udp;
			base_apps[idx_by_id[target_id]] = merged;
			by_id[target_id] = merged;
			updated++;
		} else {
			let tname = trim('' + (opts.target_app_name ?? '')) || 'Batch-Imported Domain Group';
			push(imported_items, {
				id: (target_id != '' && !exists(by_id, target_id)) ? target_id : null,
				name: tname,
				cat: default_cat,
				domains: uniq_doms
			});
		}
	}

	for (let item in imported_items) {
		let merge_union = !!item._merge_union;
		let has_explicit_id = trim('' + (item.id ?? '')) != '';
		let res = normalize_app_entry(item, cat_info.by_id, default_cat, alloc_id);
		if (res.error) {
			skipped++;
			if (length(warnings) < 20)
				push(warnings, res.error);
			continue;
		}
		for (let w in (res.warnings || [])) {
			if (length(warnings) < 20)
				push(warnings, w);
		}
		let entry = res.entry;
		let match_id = null;
		if (exists(by_id, entry.id)) {
			match_id = entry.id;
		} else if (merge_union && exists(by_name_any, lc(entry.name))) {
			match_id = by_name_any[lc(entry.name)];
			entry.id = match_id;
		} else if (!has_explicit_id) {
			let nk = lc(entry.cat) + '\n' + lc(entry.name);
			if (exists(by_name_cat, nk)) {
				match_id = by_name_cat[nk];
				entry.id = match_id;
			}
		}

		if (match_id != null) {
			if (merge_union && mode == 'merge') {
				let prev = by_id[match_id];
				let merged_doms = merge_unique_sorted(prev.domains, entry.domains, false);
				let merged_tcp = merge_unique_sorted(prev.tcp, entry.tcp, true);
				let merged_udp = merge_unique_sorted(prev.udp, entry.udp, true);
				let merged = {
					id: prev.id,
					name: prev.name,
					cat: prev.cat,
					qos_class: prev.qos_class
				};
				if (length(merged_doms) > 0) merged.domains = merged_doms;
				if (length(merged_tcp) > 0) merged.tcp = merged_tcp;
				if (length(merged_udp) > 0) merged.udp = merged_udp;
				entry = merged;
			}
			base_apps[idx_by_id[match_id]] = entry;
			by_id[match_id] = entry;
			by_name_cat[lc(entry.cat) + '\n' + lc(entry.name)] = match_id;
			by_name_any[lc(entry.name)] = match_id;
			updated++;
		} else {
			if (length(base_apps) >= APP_CATALOG_MAX_APPS) {
				skipped++;
				if (length(warnings) < 20)
					push(warnings, `Catalog limit (${APP_CATALOG_MAX_APPS}) exceeded; skipped "${entry.name}"`);
				continue;
			}
			idx_by_id[entry.id] = length(base_apps);
			by_id[entry.id] = entry;
			by_name_cat[lc(entry.cat) + '\n' + lc(entry.name)] = entry.id;
			if (!exists(by_name_any, lc(entry.name)))
				by_name_any[lc(entry.name)] = entry.id;
			push(base_apps, entry);
			added++;
		}
	}

	if (added == 0 && updated == 0)
		return { ok: false, error: length(warnings) ? warnings[0] : 'No valid app signatures parsed', warnings, skipped };
	if (mode == 'replace' && length(base_apps) == 0)
		return { ok: false, error: 'Replace import produced an empty result; cancelled to avoid clearing the catalog' };

	let doc = rebuild_catalog_doc({
		version: meta_version || existing_catalog.version,
		source: existing_catalog.source,
		categories: cat_info.list
	}, base_apps);

	let dom_seen = {};
	for (let a in doc.apps) {
		for (let d in (a.domains || []))
			dom_seen[d] = true;
	}

	return {
		ok: true,
		format: fmt,
		mode,
		added,
		updated,
		skipped,
		warnings,
		total_apps: length(doc.apps),
		total_domains: length(keys(dom_seen)),
		catalog_doc: doc
	};
};

function chunk_array(arr, size) {
	let out = [];
	for (let i = 0; i < length(arr); i += size)
		push(out, slice(arr, i, i + size));
	return out;
}

export function build_app_plan(enabled, app_sections, catalog) {
	let empty = {
		sets_nft: [],
		rule_stmts: [],
		dnsmasq_conf: '',
		active_cos_sets: [],
		domain_count: 0,
		port_count: 0,
		rule_count: 0,
		warnings: []
	};
	if (!enabled || type(app_sections) != 'array' || !length(app_sections))
		return empty;
	if (catalog == null)
		catalog = load_app_catalog();
	if (!length(catalog.apps))
		return empty;

	let warnings = [];
	let app_rule_stmts = [];
	let cat_rule_stmts = [];
	let seen_stmt = {};
	let domain_winner = {};
	let total_ports = 0;

	for (let sec in app_sections) {
		if (!is_truthy(sec.enabled ?? '1'))
			continue;

		let sec_name = sanitize_comment(sec['.name'] || 'app');
		let cos = parse_uint(sec.cos, 0, COS_MAX);
		if (cos == null) {
			push(warnings, `App rule '${sec_name}' skipped: invalid CoS '${sec.cos || ''}'`);
			continue;
		}
		let dscp_set = null;
		if (trim('' + (sec.dscp_set ?? '')) != '') {
			dscp_set = parse_dscp(sec.dscp_set);
			if (dscp_set == null) {
				push(warnings, `App rule '${sec_name}' skipped: invalid dscp_set`);
				continue;
			}
		}

		let mtype = sec.match_type == 'app' ? 'app' : 'category';
		let matched_apps = [];
		if (mtype == 'app') {
			let aid = trim('' + (sec.app_id ?? ''));
			if (aid != '' && exists(catalog.by_id, aid))
				push(matched_apps, catalog.by_id[aid]);
		} else {
			let cid = trim('' + (sec.category ?? ''));
			if (cid != '' && exists(catalog.by_cat, cid))
				matched_apps = catalog.by_cat[cid];
		}
		if (!length(matched_apps)) {
			push(warnings, `App rule '${sec_name}' skipped: unknown target`);
			continue;
		}

		let tcp_set = {};
		let udp_set = {};
		let is_app = (mtype == 'app');

		for (let app in matched_apps) {
			for (let p in (app.tcp || []))
				tcp_set['' + p] = true;
			for (let p in (app.udp || []))
				udp_set['' + p] = true;
			for (let dom in (app.domains || [])) {
				let d = normalize_domain(dom);
				if (d == null)
					continue;
				let prev = domain_winner[d];
				if (prev == null ||
				    (is_app && !prev.is_app) ||
				    (is_app == prev.is_app && cos > prev.cos)) {
					domain_winner[d] = { cos, dscp_set, is_app };
				}
			}
		}

		let tag = 'airoha-qos:__app_' + sec_name;
		let tcp_list = sort(keys(tcp_set));
		let udp_list = sort(keys(udp_set));
		total_ports += length(tcp_list) + length(udp_list);

		let ctm_hex = sprintf('0x%08x', 0x08000000 | ((cos & 7) << 24));
		let ctm_stmt = `ct mark set ct mark & 0xf0ffffff | ${ctm_hex}`;
		for (let pair in [['tcp', tcp_list], ['udp', udp_list]]) {
			let l4 = pair[0];
			let plist = pair[1];
			for (let chunk in chunk_array(plist, 48)) {
				let expr = format_port_expr(join(',', chunk));
				if (expr == null)
					continue;
				for (let dir_key in ['dport', 'sport']) {
					let target_stmts = is_app ? app_rule_stmts : cat_rule_stmts;
					if (dscp_set != null) {
						for (let fam in ['ip', 'ip6']) {
							let s = `\t\tmeta nfproto ${fam == 'ip' ? 'ipv4' : 'ipv6'} ${l4} ${dir_key} ${expr} ${fam} dscp set ${dscp_set} ${ctm_stmt} counter meta priority set 0:${cos} return comment "${tag}"`;
							if (!exists(seen_stmt, s)) {
								seen_stmt[s] = true;
								push(target_stmts, s);
							}
						}
					} else {
						let s = `\t\t${l4} ${dir_key} ${expr} ${ctm_stmt} counter meta priority set 0:${cos} return comment "${tag}"`;
						if (!exists(seen_stmt, s)) {
							seen_stmt[s] = true;
							push(target_stmts, s);
						}
					}
				}
			}
		}
	}

	let doms_by_cos = {};
	let dscp_by_cos = {};
	let all_doms = sort(keys(domain_winner));
	for (let d in all_doms) {
		let info = domain_winner[d];
		let ck = '' + info.cos;
		if (!exists(doms_by_cos, ck))
			doms_by_cos[ck] = [];
		push(doms_by_cos[ck], d);
		if (info.dscp_set != null && !exists(dscp_by_cos, ck))
			dscp_by_cos[ck] = info.dscp_set;
	}

	let sets_nft = [];
	let dom_stmts = [];
	let dns_lines = [];
	let active_cos_sets = [];
	let cos_keys = sort(keys(doms_by_cos), (a, b) => (+b) - (+a));

	for (let ck in cos_keys) {
		let cos = +ck;
		let dlist = doms_by_cos[ck];
		let set4 = `airoha_qos_app_c${cos}_v4`;
		let set6 = `airoha_qos_app_c${cos}_v6`;
		let dscp_set = exists(dscp_by_cos, ck) ? dscp_by_cos[ck] : null;
		let tag = `airoha-qos:__app_dom_c${cos}`;
		push(active_cos_sets, cos);

		push(sets_nft, [
			`set ${set4} {`,
			'\ttype ipv4_addr',
			'\tflags timeout',
			'\ttimeout 12h',
			'}',
			`set ${set6} {`,
			'\ttype ipv6_addr',
			'\tflags timeout',
			'\ttimeout 12h',
			'}'
		]);

		let d4 = dscp_set != null ? ` ip dscp set ${dscp_set}` : '';
		let d6 = dscp_set != null ? ` ip6 dscp set ${dscp_set}` : '';
		let ctm_hex = sprintf('0x%08x', 0x08000000 | ((cos & 7) << 24));
		let ctm_stmt = `ct mark set ct mark & 0xf0ffffff | ${ctm_hex}`;
		push(dom_stmts, `\t\tip daddr @${set4}${d4} ${ctm_stmt} counter meta priority set 0:${cos} return comment "${tag}"`);
		push(dom_stmts, `\t\tip saddr @${set4}${d4} ${ctm_stmt} counter meta priority set 0:${cos} return comment "${tag}"`);
		push(dom_stmts, `\t\tip6 daddr @${set6}${d6} ${ctm_stmt} counter meta priority set 0:${cos} return comment "${tag}"`);
		push(dom_stmts, `\t\tip6 saddr @${set6}${d6} ${ctm_stmt} counter meta priority set 0:${cos} return comment "${tag}"`);

		for (let chunk in chunk_array(dlist, 10))
			push(dns_lines, `nftset=/${join('/', chunk)}/4#inet#fw4#${set4},6#inet#fw4#${set6}`);
	}

	let all_stmts = [...dom_stmts, ...app_rule_stmts, ...cat_rule_stmts];
	let flat_sets = [];
	for (let blk in sets_nft)
		push(flat_sets, join('\n', blk));

	let dnsmasq_conf = length(dns_lines)
		? ('# Managed by luci-app-airoha-qos — do not edit manually\n' + join('\n', dns_lines) + '\n')
		: '';

	return {
		sets_nft: flat_sets,
		rule_stmts: all_stmts,
		dnsmasq_conf,
		active_cos_sets,
		domain_count: length(all_doms),
		port_count: total_ports,
		rule_count: length(all_stmts),
		warnings
	};
};

const ETS_PRIOMAP_LIST = ['7', '6', '5', '4', '3', '2', '1', '0', '7', '6', '5', '4', '3', '2', '1', '0'];
const ETS_PRIOMAP_STR = join(' ', ETS_PRIOMAP_LIST);

export function parse_tc_rate_kbps(str) {
	if (str == null)
		return null;
	let s = lc(trim('' + str));
	let m = match(s, /^([0-9]+(\.[0-9]+)?)(bit|kbit|mbit|gbit|tbit|bps|kbps|mbps|gbps)$/);
	if (m == null)
		return null;
	let val = +m[1];
	let unit = m[3];
	let kbps;
	if (unit == 'bit')
		kbps = val / 1000.0;
	else if (unit == 'kbit')
		kbps = val;
	else if (unit == 'mbit')
		kbps = val * 1000.0;
	else if (unit == 'gbit')
		kbps = val * 1000000.0;
	else if (unit == 'tbit')
		kbps = val * 1000000000.0;
	else if (unit == 'bps')
		kbps = val * 8.0 / 1000.0;
	else if (unit == 'kbps')
		kbps = val * 8.0;
	else if (unit == 'mbps')
		kbps = val * 8000.0;
	else if (unit == 'gbps')
		kbps = val * 8000000.0;
	else
		return null;
	return int(kbps + 0.5);
};

export function parse_tc_size_bytes(str) {
	if (str == null)
		return null;
	let s = lc(trim('' + str));
	let m = match(s, /^([0-9]+(\.[0-9]+)?)(b|kb|kib|k|mb|mib|m|gb|gib|g)?$/);
	if (m == null)
		return null;
	let val = +m[1];
	let unit = m[3] || 'b';
	let bytes;
	if (unit == 'b')
		bytes = val;
	else if (unit == 'kb' || unit == 'kib' || unit == 'k')
		bytes = val * 1024.0;
	else if (unit == 'mb' || unit == 'mib' || unit == 'm')
		bytes = val * 1048576.0;
	else if (unit == 'gb' || unit == 'gib' || unit == 'g')
		bytes = val * 1073741824.0;
	else
		return null;
	return int(bytes + 0.5);
};

/**
 * Parse `tc [-s] qdisc show dev <dev>` output, extracting both outer TBF
 * port shaper and inner (or root) 8-VoQ ETS/SP scheduler so coexisting
 * `root 1: tbf` + `parent 1:1 10: ets` is accurately represented.
 */
export function parse_tc_qdisc(qdisc_raw) {
	let out = {
		mode: 'none',
		sched_mode: 'none',
		has_tbf: false,
		has_ets: false,
		has_mqprio: false,
		tbf_handle: null,
		tbf_is_root: false,
		rate: null,
		rate_kbps: null,
		burst: null,
		burst_bytes: null,
		ets_handle: null,
		ets_parent: null,
		bands: 0,
		strict: 0,
		quanta: [],
		priomap: null,
		shaper: null
	};
	if (qdisc_raw == null || trim('' + qdisc_raw) == '')
		return out;

	for (let raw_line in split('' + qdisc_raw, '\n')) {
		let line = trim(raw_line);
		if (substr(line, 0, 6) != 'qdisc ')
			continue;

		let tbf_m = match(line, /^qdisc tbf ([0-9a-fA-F]+:)[ \t]+(root|parent[ \t]+[0-9a-fA-F:]+)([ \t]|$)/);
		if (tbf_m != null) {
			let rate_m = match(line, /[ \t]rate[ \t]+([^ \t\n]+)/);
			let burst_m = match(line, /[ \t]burst[ \t]+([^ \t\n]+)/);
			if (rate_m != null && burst_m != null) {
				out.has_tbf = true;
				out.tbf_handle = tbf_m[1];
				out.tbf_is_root = (tbf_m[2] == 'root');
				out.rate = rate_m[1];
				out.rate_kbps = parse_tc_rate_kbps(rate_m[1]);
				out.burst = burst_m[1];
				out.burst_bytes = parse_tc_size_bytes(burst_m[1]);
				out.shaper = {
					rate: out.rate,
					rate_kbps: out.rate_kbps,
					burst: out.burst,
					burst_bytes: out.burst_bytes
				};
				continue;
			}
		}

		let ets_m = match(line, /^qdisc ets ([0-9a-fA-F]+:)[ \t]+(root|parent[ \t]+([0-9a-fA-F:]+))([ \t]|$)/);
		if (ets_m != null) {
			let bands_m = match(line, /[ \t]bands[ \t]+([0-9]+)/);
			if (bands_m != null) {
				let strict_m = match(line, /[ \t]strict[ \t]+([0-9]+)/);
				let quanta_m = match(line, /[ \t]quanta[ \t]+([0-9]+([ \t]+[0-9]+)*)/);
				let prio_m = match(line, /[ \t]priomap[ \t]+([0-9]+([ \t]+[0-9]+)*)/);
				out.has_ets = true;
				out.ets_handle = ets_m[1];
				out.ets_parent = (ets_m[2] == 'root') ? 'root' : ets_m[3];
				out.bands = +bands_m[1];
				out.strict = strict_m != null ? +strict_m[1] : 0;
				out.quanta = quanta_m != null ? map(split(trim(quanta_m[1]), /[ \t]+/), x => +x) : [];
				out.priomap = prio_m != null ? join(' ', split(trim(prio_m[1]), /[ \t]+/)) : null;
				continue;
			}
		}

		if (!out.has_ets && match(line, /^qdisc mqprio[ \t]+/) != null) {
			out.has_mqprio = true;
			out.bands = VOQ_COUNT;
			out.strict = VOQ_COUNT;
		}
	}

	if (out.has_ets)
		out.sched_mode = (out.strict == VOQ_COUNT) ? 'sp' : 'ets';
	else if (out.has_mqprio)
		out.sched_mode = 'sp';

	if (out.has_tbf && out.sched_mode == 'sp')
		out.mode = 'tbf+sp';
	else if (out.has_tbf && out.sched_mode == 'ets')
		out.mode = 'tbf+ets';
	else if (out.has_tbf)
		out.mode = 'tbf';
	else
		out.mode = out.sched_mode;

	return out;
};

/**
 * Build validated tc argv arrays for a single NI or PON port section.
 * Decouples 8-VoQ scheduling (`none`/`ets`/`sp`) from hardware port shaping
 * (`shaper_kbps`, 0 = unlimited), cascading `root 1: tbf` + `parent 1:1 10: ets`
 * when both are active. Legacy UCI `egress_mode='tbf'` maps to `none` + shaper.
 */
export function build_port_tc_plan(sec) {
	let dev = trim('' + (sec.device ?? ''));
	if (!valid_netdev_name(dev))
		return { error: `Invalid device name '${dev}'` };

	let missing_fields = [];
	let enabled_missing = (sec.enabled == null || trim('' + sec.enabled) == '');
	if (enabled_missing)
		push(missing_fields, 'enabled');

	let enabled = is_truthy(sec.enabled ?? '1');
	let mode_missing = enabled && (sec.egress_mode == null || trim('' + sec.egress_mode) == '');
	if (mode_missing)
		push(missing_fields, 'egress_mode');

	let raw_mode = enabled ? trim('' + (sec.egress_mode ?? 'none')) : 'none';
	let legacy_tbf = false;
	let egress_mode = raw_mode;
	if (egress_mode == 'mqprio') {
		egress_mode = 'sp';
	} else if (egress_mode == 'tbf') {
		egress_mode = 'none';
		legacy_tbf = true;
	} else if (egress_mode != 'none' && egress_mode != 'ets' && egress_mode != 'sp') {
		return { error: `Unsupported egress_mode '${raw_mode}' on ${dev}` };
	}

	let shaper_kbps = 0;
	let shaper_burst = 0;
	if (enabled) {
		let rate_raw = sec.shaper_kbps;
		let rate_str = rate_raw == null ? '' : trim('' + rate_raw);
		if (rate_str != '') {
			let parsed = parse_uint(rate_str, 0, HOSTPOL_RATE_MAX_KBPS);
			if (parsed == null)
				return { error: `Invalid TBF shaper parameters on ${dev}` };
			shaper_kbps = parsed;
		}
		if (legacy_tbf && shaper_kbps == 0)
			return { error: `Invalid TBF shaper parameters on ${dev}` };

		if (shaper_kbps > 0) {
			let burst_raw = sec.shaper_burst;
			let burst_str = (burst_raw == null || trim('' + burst_raw) == '')
				? ('' + TBF_DEFAULT_BURST)
				: trim('' + burst_raw);
			let burst = parse_uint(burst_str, INGRESS_MIN_BURST, TBF_MAX_BURST);
			if (burst == null)
				return { error: `Invalid TBF shaper parameters on ${dev}` };
			if (burst < TBF_MIN_BURST)
				burst = TBF_MIN_BURST;
			shaper_burst = burst;
		}
	}

	let strict_bands = 0;
	let quanta = [];
	if (egress_mode == 'sp') {
		strict_bands = VOQ_COUNT;
	} else if (egress_mode == 'ets') {
		if (sec.strict_bands == null || trim('' + sec.strict_bands) == '')
			push(missing_fields, 'strict_bands');
		strict_bands = parse_uint(sec.strict_bands ?? '0', 0, VOQ_COUNT);
		if (strict_bands == null)
			return { error: `Invalid strict_bands on ${dev}` };
		if (strict_bands < VOQ_COUNT) {
			for (let b = VOQ_COUNT - 1 - strict_bands; b >= 0; b--) {
				let qv = parse_uint(sec['voq' + b + '_quantum'] ?? '1500', 256, 1048576);
				if (qv == null)
					return { error: `Invalid quantum for VoQ ${b} on ${dev}` };
				push(quanta, qv);
			}
		}
	}

	let tbf_cmd = null;
	let tbf_change_cmd = null;
	let tbf_fifo_cmd = null;
	let ets_cmd = null;
	let egress_cmds = [];

	if (shaper_kbps > 0) {
		/* Match Linux sch_tbf 50ms latency limit: rate_bps/8 * 0.05 + burst = kbps * 25 / 4 + burst */
		let tbf_limit = int((shaper_kbps * 25) / 4) + shaper_burst;
		if (tbf_limit < shaper_burst * 2)
			tbf_limit = shaper_burst * 2;
		if (tbf_limit > 1073741824)
			tbf_limit = 1073741824;
		tbf_cmd = [
			'tc', 'qdisc', 'replace', 'dev', dev, 'root', 'handle', '1:', 'tbf',
			'rate', shaper_kbps + 'kbit', 'burst', '' + shaper_burst, 'latency', '50ms'
		];
		tbf_change_cmd = [
			'tc', 'qdisc', 'change', 'dev', dev, 'root', 'handle', '1:', 'tbf',
			'rate', shaper_kbps + 'kbit', 'burst', '' + shaper_burst, 'latency', '50ms'
		];
		/*
		 * Atomic replacement child for tbf+ets -> tbf-only transitions:
		 * Linux sch_tbf.c:tbf_graft() sets q->qdisc = &noop_qdisc on
		 * `tc qdisc del dev <dev> parent 1:1`, which permanently blackholes TX.
		 */
		tbf_fifo_cmd = [
			'tc', 'qdisc', 'replace', 'dev', dev, 'parent', '1:1', 'bfifo',
			'limit', '' + tbf_limit
		];
		push(egress_cmds, tbf_cmd);
	}

	if (egress_mode == 'sp' || egress_mode == 'ets') {
		let cmd = (shaper_kbps > 0)
			? ['tc', 'qdisc', 'replace', 'dev', dev, 'parent', '1:1', 'handle', '10:', 'ets', 'bands', '8', 'strict', '' + strict_bands]
			: ['tc', 'qdisc', 'replace', 'dev', dev, 'root', 'handle', '1:', 'ets', 'bands', '8', 'strict', '' + strict_bands];
		if (length(quanta) > 0) {
			push(cmd, 'quanta');
			for (let qv in quanta)
				push(cmd, '' + qv);
		}
		push(cmd, 'priomap', ...ETS_PRIOMAP_LIST);
		ets_cmd = cmd;
		push(egress_cmds, ets_cmd);
	}

	let ingress_cmds = [];
	let ingress_enable = enabled && is_truthy(sec.ingress_enable ?? '0');
	if (ingress_enable) {
		let cir = parse_uint(sec.ingress_cir_kbps, 1, HOSTPOL_RATE_MAX_KBPS);
		let pir = parse_uint(sec.ingress_pir_kbps ?? sec.ingress_cir_kbps, 1, HOSTPOL_RATE_MAX_KBPS);
		let burst = parse_uint(sec.ingress_burst ?? ('' + TBF_DEFAULT_BURST), INGRESS_MIN_BURST, TBF_MAX_BURST);
		if (cir == null || pir == null || burst == null)
			return { error: `Invalid ingress policer parameters on ${dev}` };
		if (pir < cir)
			pir = cir;
		push(ingress_cmds, ['tc', 'qdisc', 'replace', 'dev', dev, 'clsact']);
		let filter_cmd = [
			'tc', 'filter', 'replace', 'dev', dev, 'ingress',
			'protocol', 'all', 'pref', '10', 'flower', 'skip_sw',
			'action', 'police', 'rate', cir + 'kbit'
		];
		if (pir > cir)
			push(filter_cmd, 'peakrate', pir + 'kbit', 'mtu', '16384');
		push(filter_cmd, 'burst', '' + burst, 'conform-exceed', 'drop/ok');
		push(ingress_cmds, filter_cmd);
	}

	return {
		device: dev,
		enabled: enabled,
		missing_fields: missing_fields,
		egress_mode: egress_mode,
		shaper_kbps: shaper_kbps,
		shaper_burst: shaper_burst,
		strict_bands: strict_bands,
		quanta: quanta,
		tbf_cmd: tbf_cmd,
		tbf_change_cmd: tbf_change_cmd,
		tbf_fifo_cmd: tbf_fifo_cmd,
		ets_cmd: ets_cmd,
		egress_cmds: egress_cmds,
		root_cmd: length(egress_cmds) > 0 ? egress_cmds[0] : null,
		ingress_enable: ingress_enable,
		ingress_cmds: ingress_cmds
	};
};

/**
 * Preflight validation for UCI port sections before touching live tc qdiscs.
 * Refuses incomplete sections whose missing egress_mode / strict_bands would
 * otherwise tear down or downgrade an active scheduler, while allowing clean
 * teardown of unconfigured ports (`live_only=true`) and explicit `enabled='0'`.
 */
export function check_port_preflight(plan, st, live_only) {
	if (live_only || !plan || !plan.enabled)
		return { ok: true, missing: [], reason: null };

	let missing = plan.missing_fields || [];
	let critical = [];
	for (let f in missing) {
		if (f == 'egress_mode' || f == 'strict_bands')
			push(critical, f);
	}
	if (length(critical) == 0)
		return { ok: true, missing: [], reason: null };

	return {
		ok: false,
		missing: missing,
		reason: `port ${plan.device}: refusing incomplete port UCI section (missing: ${join(', ', missing)}); preserving existing live qdisc`
	};
};

/**
 * Build rollback tc commands to restore a port's pre-apply qdisc state if a
 * transition fails mid-way. Falls back to `tc qdisc del dev <dev> root` when
 * the port previously used the default kernel qdisc.
 */
export function build_port_rollback_cmds(dev, live) {
	let cmds = [];
	if (!valid_netdev_name(dev))
		return cmds;

	let has_tbf = (live != null && live.has_tbf && live.tbf_is_root && (live.rate_kbps || 0) > 0);
	let has_ets = (live != null && live.has_ets && live.bands == VOQ_COUNT);
	if (!has_tbf && !has_ets) {
		push(cmds, ['tc', 'qdisc', 'del', 'dev', dev, 'root']);
		return cmds;
	}

	if (has_tbf) {
		let burst = live.burst_bytes || TBF_DEFAULT_BURST;
		if (burst < TBF_MIN_BURST)
			burst = TBF_MIN_BURST;
		if (burst > TBF_MAX_BURST)
			burst = TBF_MAX_BURST;
		push(cmds, [
			'tc', 'qdisc', 'replace', 'dev', dev, 'root', 'handle', '1:', 'tbf',
			'rate', live.rate_kbps + 'kbit', 'burst', '' + burst, 'latency', '50ms'
		]);
	}

	if (has_ets) {
		let strict = live.strict ?? 0;
		let cmd = has_tbf
			? ['tc', 'qdisc', 'replace', 'dev', dev, 'parent', '1:1', 'handle', '10:', 'ets', 'bands', '8', 'strict', '' + strict]
			: ['tc', 'qdisc', 'replace', 'dev', dev, 'root', 'handle', '1:', 'ets', 'bands', '8', 'strict', '' + strict];
		if (strict < VOQ_COUNT && length(live.quanta || []) == VOQ_COUNT - strict) {
			push(cmd, 'quanta');
			for (let qv in live.quanta)
				push(cmd, '' + qv);
		}
		if (live.priomap) {
			push(cmd, 'priomap');
			for (let p in split(trim(live.priomap), /[ \t]+/))
				if (p != '')
					push(cmd, p);
		} else {
			push(cmd, 'priomap', ...ETS_PRIOMAP_LIST);
		}
		push(cmds, cmd);
	}

	return cmds;
};

/**
 * Compare live `tc qdisc show` state against a planned port tc config so the
 * applier can skip no-ops and use zero-drop `tc qdisc change` when only TBF
 * rate/burst changed while keeping child 8-VoQ ETS intact.
 */
export function match_port_tc_live(qdisc_out, plan) {
	let live = parse_tc_qdisc(qdisc_out);
	let want_tbf = (plan != null && (plan.shaper_kbps || 0) > 0);
	let want_ets = (plan != null && (plan.egress_mode == 'ets' || plan.egress_mode == 'sp'));

	let tbf_root_present = (live.has_tbf && live.tbf_is_root && live.tbf_handle == '1:');
	let expect_rate = (want_tbf && plan.shaper_kbps >= 1000000)
		? (int(plan.shaper_kbps / 1000) * 1000)
		: (plan ? plan.shaper_kbps : 0);
	let tbf_ok = !want_tbf ? !live.has_tbf : (
		tbf_root_present &&
		live.rate_kbps != null &&
		(live.rate_kbps >= expect_rate - 1 && live.rate_kbps <= expect_rate + 1) &&
		live.burst_bytes != null &&
		(live.burst_bytes >= plan.shaper_burst - 1024 && live.burst_bytes <= plan.shaper_burst + 1024)
	);

	let ets_ok = false;
	if (!want_ets) {
		ets_ok = (!live.has_ets && !live.has_mqprio);
	} else {
		let expect_parent = want_tbf ? '1:1' : 'root';
		let expect_handle = want_tbf ? '10:' : '1:';
		let q_match = (length(live.quanta) == length(plan.quanta || []));
		if (q_match) {
			for (let i = 0; i < length(live.quanta); i++) {
				if (live.quanta[i] != plan.quanta[i]) {
					q_match = false;
					break;
				}
			}
		}
		ets_ok = (
			live.has_ets &&
			live.ets_parent == expect_parent &&
			live.ets_handle == expect_handle &&
			live.bands == VOQ_COUNT &&
			live.strict == (plan.strict_bands || 0) &&
			q_match &&
			live.priomap == ETS_PRIOMAP_STR
		);
	}

	return {
		live,
		want_tbf,
		want_ets,
		tbf_root_present,
		tbf_ok,
		ets_ok,
		full_match: tbf_ok && ets_ok,
		can_hot_change_tbf: want_tbf && tbf_root_present && !tbf_ok
	};
};

export function parse_mirror(text) {
	if (text == null)
		return unsupported_hw_block({ enabled: false, mode: 'global', port: 0, arg1: 0, arg2: 0, len: 0, mirrored_flows: 0, mire: [] });
	let m = match(trim(text), /enabled=([01])(\s+mode=(global|selective))?\s+arg0=([0-9]+)\s+arg1=([0-9]+)\s+arg2=([0-9]+)\s+len=([0-9]+)\s+ctrl=([^ \t\n]+)\s+mirror_len=([^ \t\n]+)(\s+mirrored_flows=([0-9]+))?/);
	if (m == null)
		return { available: false, enabled: false, mode: 'global', port: 0, arg1: 0, arg2: 0, len: 0, mirrored_flows: 0, mire: [] };
	let mire = [];
	let mire_ctrl = null;
	for (let line in split(text, '\n')) {
		let s = trim(line);
		let mc = match(s, /^mire_ctrl=(0x[0-9a-fA-F]+)\s+drop_src=([01])\s+keep_old=([01])\s+lspid_remap=([01])/);
		if (mc != null) {
			mire_ctrl = { raw: mc[1], drop_src: mc[2] == '1', keep_old: mc[3] == '1', lspid_remap: mc[4] == '1' };
			continue;
		}
		let mr = match(s, /^mire\[([0-3])\]\s+mode=([a-z]+)\(([0-9]+)\)\s+lspid=([0-9]+)\s+ldpid=([0-9]+)\s+flowid=([0-9]+)\s+dst_ldpid=([0-9]+)\s+rx_mirror=([01])/);
		if (mr != null) {
			push(mire, {
				session: +mr[1], mode: mr[2], mode_id: +mr[3],
				lspid: +mr[4], ldpid: +mr[5], flowid: +mr[6],
				dst_ldpid: +mr[7], rx_mirror: mr[8] == '1'
			});
		}
	}
	return {
		available: true,
		enabled: (m[1] == '1'),
		mode: m[3] || 'global',
		port: +m[4],
		arg1: +m[5],
		arg2: +m[6],
		len: +m[7],
		ctrl: m[8],
		mirror_len_reg: m[9],
		mirrored_flows: m[11] != null ? +m[11] : 0,
		mire_ctrl,
		mire
	};
};

export function build_dos_plan(enabled, global_sec) {
	global_sec = global_sec || {};
	let dos_en = enabled && is_truthy(global_sec.dos_enabled ?? '0');
	let dos_cmds = [];

	if (!dos_en) {
		return {
			dos_enabled: false,
			te_flow_cmd: 'dos off',
			dos_cmds: []
		};
	}

	/*
	 * Always program non-zero flood thresholds BEFORE enabling flood types
	 * and port masks; hardware reset values are 0, which would drop normal
	 * ICMP/SYN/FIN packets as soon as the engine is armed.
	 */
	let icmp_th = parse_uint(global_sec.dos_icmp_th, 1, 65535) ?? DOS_DEFAULT_ICMP_TH;
	push(dos_cmds, `th icmp_flood ${icmp_th}`);
	push(dos_cmds, `l2-th icmp_flood ${icmp_th}`);

	let fin_th = parse_uint(global_sec.dos_fin_th, 1, 65535) ?? DOS_DEFAULT_FIN_TH;
	push(dos_cmds, `th fin_flood ${fin_th}`);
	push(dos_cmds, `l2-th fin_flood ${fin_th}`);

	let syn_th = parse_uint(global_sec.dos_syn_th, 1, 65535) ?? DOS_DEFAULT_SYN_TH;
	push(dos_cmds, `th syn_flood ${syn_th}`);
	push(dos_cmds, `l2-th syn_flood ${syn_th}`);

	let disabled_raw = global_sec.dos_disabled_types;
	let disabled_set = {};
	if (type(disabled_raw) == 'array') {
		for (let item in disabled_raw)
			disabled_set[trim('' + item)] = true;
	} else if (type(disabled_raw) == 'string' && trim(disabled_raw) != '') {
		for (let item in split(trim(disabled_raw), /[ ,\t]+/))
			if (item != '')
				disabled_set[item] = true;
	}

	let allow_syn1024 = is_truthy(global_sec.dos_allow_syn1024 ?? '0');

	for (let tname in DOS_TYPES) {
		/*
		 * Hardware syn1024 matches any TCP packet with SYN=1 and sport < 1024,
		 * which includes legitimate SYN+ACK replies from HTTP/80 & HTTPS/443
		 * servers arriving on WAN (port 7). Keep it OFF unless explicitly opted in.
		 */
		let is_off = exists(disabled_set, tname) || (tname == 'syn1024' && !allow_syn1024);
		let state = is_off ? 'off' : 'on';
		push(dos_cmds, `type ${tname} ${state}`);
		push(dos_cmds, `l2-type ${tname} ${state}`);
	}

	let mask = trim('' + (global_sec.dos_port_mask ?? ''));
	if (!match(mask, /^0x[0-9a-fA-F]{1,16}$/))
		mask = DOS_DEFAULT_PORT_MASK;
	push(dos_cmds, `port-mask ${mask}`);
	push(dos_cmds, `l2-port-mask ${mask}`);

	return {
		dos_enabled: true,
		te_flow_cmd: 'dos on',
		dos_cmds: dos_cmds
	};
};

export function diff_policer_commands(current_list, sections, is_group) {
	let max_slots = is_group ? GROUP_SLOTS_MAX : FLOW_SLOTS_MAX;
	let cmd_name = is_group ? 'grp' : 'policer';
	let free_name = is_group ? 'grp-free' : 'policer-free';
	let desired = {};
	let ordered = [];
	let warnings = [];

	for (let sec in (sections || [])) {
		if (!is_truthy(sec.enabled ?? '1'))
			continue;
		let raw_slot = is_group ? (sec.group ?? sec.slot) : sec.slot;
		let slot = parse_uint(raw_slot, 0, max_slots - 1);
		if (slot == null) {
			push(warnings, `${cmd_name} rule skipped: invalid slot '${raw_slot ?? ''}'`);
			continue;
		}
		if (exists(desired, '' + slot)) {
			push(warnings, `Duplicate ${cmd_name} slot ${slot} skipped`);
			continue;
		}
		let cir = parse_uint(sec.cir_kbps, 1, HOSTPOL_RATE_MAX_KBPS);
		let pir = parse_uint(sec.pir_kbps ?? sec.cir_kbps, 1, HOSTPOL_RATE_MAX_KBPS);
		let cbs = parse_uint(sec.cbs ?? '2048', 1, QOS_POL_BURST_MAX);
		let pbs = parse_uint(sec.pbs ?? sec.cbs ?? '4095', 1, QOS_POL_BURST_MAX);
		if (cir == null || pir == null || cbs == null || pbs == null) {
			push(warnings, `${cmd_name} slot ${slot} skipped: invalid rate/burst`);
			continue;
		}
		if (pir < cir)
			pir = cir;
		let item = { slot, cir_kbps: cir, pir_kbps: pir, cbs, pbs };
		desired['' + slot] = item;
		push(ordered, item);
	}

	let cur_map = {};
	let cmds = [];
	for (let cur in (current_list || [])) {
		let s = cur.slot ?? cur.group;
		if (s == null)
			continue;
		cur_map['' + s] = cur;
		let want = desired['' + s];
		if (want == null) {
			push(cmds, `${free_name} ${s}`);
			delete cur_map['' + s];
		}
	}

	sort(ordered, (a, b) => a.slot - b.slot);
	for (let want in ordered) {
		let cur = cur_map['' + want.slot];
		if (cur == null ||
		    cur.cir_kbps != want.cir_kbps ||
		    cur.pir_kbps != want.pir_kbps ||
		    cur.cbs != want.cbs ||
		    cur.pbs != want.pbs) {
			push(cmds, `${cmd_name} ${want.slot} ${want.cir_kbps} ${want.pir_kbps} ${want.cbs} ${want.pbs}`);
		}
	}

	return { cmds, warnings };
};

function pack_wred_profile(unmark_dp, mark_dp, unmark_idx, mark_idx) {
	let w = [0, 0, 0, 0, 0, 0, ((mark_idx & 0xf) << 4) | (unmark_idx & 0xf), 0];
	for (let i = 0; i < 16; i++) {
		let bp = i * 6;
		let wi = int(bp / 32);
		let sh = bp % 32;
		let uv = unmark_dp[i] & 0x3f;
		let mv = mark_dp[i] & 0x3f;
		w[wi] |= (uv << sh) & 0xffffffff;
		w[3 + wi] |= (mv << sh) & 0xffffffff;
		if (sh > 26) {
			w[wi + 1] |= uv >> (32 - sh);
			w[3 + wi + 1] |= mv >> (32 - sh);
		}
	}
	return map(w, x => sprintf('0x%08x', x));
}

export function build_wred_commands(enabled, global_sec) {
	global_sec = global_sec || {};
	let wred_en = enabled && is_truthy(global_sec.wred_enabled ?? '0');
	let prof = wred_en ? (parse_uint(global_sec.wred_profile ?? '1', 1, 31) ?? 1) : 0;
	let ecn_en = wred_en && is_truthy(global_sec.wred_ecn ?? '0') ? 1 : 0;
	let max_q = parse_uint(global_sec.wred_queues ?? '64', 1, 64) ?? 64;
	let cmds = [];

	if (!wred_en) {
		push(cmds, 'wred-ctrl 0 0');
		push(cmds, 'wred-cfg 0 0 0');
		for (let i = 0; i < 4; i++)
			push(cmds, `pie ${i} 0`);
		for (let q = 0; q < max_q; q++)
			push(cmds, `wred ${q} 0 all`);
		return cmds;
	}

	/*
	 * Legacy debugfs AQM drop-profile curves (not active on AN7581 native QDMA):
	 *   - Hardware indexes dp[0..15] by bucket = AFGS >> idx (free buffers!).
	 *     bucket >= 16 bypasses early drop (0% drop); bucket 0 = near-empty free pool
	 *     (maximum congestion -> highest drop probability 63/63).
	 *   - Curves are therefore DESCENDING from bucket 0 (full) to 15 (idle):
	 *       preset 1 (gentle):     intervenes below ~50% free window
	 *       preset 2 (moderate):   intervenes below ~62% free window
	 *       preset 3 (aggressive): intervenes below ~81% free window
	 *   - Pool-matched shifts (verified against live wred_afgs):
	 *       LAN DeepQ  (10832 bufs, q=0..15):  profiles 1..3, idx=9 (16*512 = 8192)
	 *       CPU RX     (  512 bufs, q=16..23): profiles 4..6, idx=5 (16*32  =  512)
	 *       WAN/PON DQ ( 1024 bufs, q=24..63): profiles 7..9, idx=6 (16*64  = 1024)
	 */
	let curves = [
		[
			[63, 32, 20, 12, 8, 4, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0],
			[63, 63, 63, 56, 48, 36, 26, 18, 12, 8, 4, 2, 0, 0, 0, 0]
		],
		[
			[63, 60, 52, 42, 32, 22, 14, 8, 4, 2, 0, 0, 0, 0, 0, 0],
			[63, 63, 63, 63, 63, 56, 46, 36, 28, 20, 14, 8, 4, 2, 0, 0]
		],
		[
			[63, 63, 63, 58, 48, 36, 26, 18, 12, 8, 4, 2, 1, 0, 0, 0],
			[63, 63, 63, 63, 63, 63, 58, 48, 38, 28, 20, 14, 8, 4, 2, 0]
		]
	];

	// LAN DeepQ profiles 1..3 (idx=9), CPU profiles 4..6 (idx=5), WAN/PON profiles 7..9 (idx=6)
	let banks = [
		{ base: 1, idx: 9 },
		{ base: 4, idx: 5 },
		{ base: 7, idx: 6 }
	];
	for (let b in banks) {
		for (let i = 0; i < 3; i++) {
			let words = pack_wred_profile(curves[i][0], curves[i][1], b.idx, b.idx);
			push(cmds, `wred-prof ${b.base + i} ${join(' ', words)}`);
		}
	}

	// EWMA smoothing weight=2 (1/4), sel_worst=1 so unused EQ1=16383 never masks EQ0 congestion.
	push(cmds, 'wred-cfg 0 2 1');

	// Protect strict interactive VoQs 5..7 (profile 0 = 0% drop),
	// and apply calibrated AQM curve on VoQs 0..4 (earlier drop on bulk VoQs 0..1).
	for (let q = 0; q < max_q; q++) {
		let q_prof = prof;
		let q_bulk = prof;
		if (prof <= 3) {
			let bank_off = (q < 16) ? 0 : ((q < 24) ? 3 : 6);
			let bulk_idx = (prof < 3) ? (prof + 1) : 3;
			q_prof = bank_off + prof;
			q_bulk = bank_off + bulk_idx;
		}
		for (let f = 0; f < 2; f++)
			push(cmds, `wred ${q} ${q_bulk} ${f}`);
		for (let f = 2; f < 5; f++)
			push(cmds, `wred ${q} ${q_prof} ${f}`);
		for (let f = 5; f < 8; f++)
			push(cmds, `wred ${q} 0 ${f}`);
	}

	// Enable per-port AQM evaluation; VoQs 5..7 stay lossless via profile 0.
	for (let i = 0; i < 4; i++)
		push(cmds, `pie ${i} 0xffffffff`);
	push(cmds, `wred-ctrl 1 ${ecn_en}`);
	return cmds;
};

export function wred_matches_live(parsed, enabled, global_sec) {
	if (!parsed || !parsed.available)
		return false;
	global_sec = global_sec || {};
	let want_wred = enabled && is_truthy(global_sec.wred_enabled ?? '0');
	if (!want_wred)
		return !parsed.wred_hw_en && !parsed.wred_port_active && length(parsed.wred_queues || []) == 0;

	let prof = parse_uint(global_sec.wred_profile ?? '1', 1, 31) ?? 1;
	let want_ecn = is_truthy(global_sec.wred_ecn ?? '0');
	let max_q = parse_uint(global_sec.wred_queues ?? '64', 1, 64) ?? 64;

	if (!parsed.wred_hw_en || parsed.wred_ecn_hw_en != want_ecn)
		return false;
	if (parsed.wred_fast_decay !== false || parsed.wred_afgs_weight !== 2 || parsed.wred_sel_worst !== true)
		return false;
	let pie = parsed.pie_wred_port_en || [];
	if (length(pie) != 4)
		return false;
	for (let w in pie) {
		if (lc('' + w) != 'ffffffff')
			return false;
	}

	let qmap = {};
	for (let row in (parsed.wred_queues || []))
		qmap[row.queue] = row.fields || [];
	for (let q = 0; q < max_q; q++) {
		let f = qmap[q];
		if (!f || length(f) < 8)
			return false;
		let q_prof = prof;
		let q_bulk = prof;
		if (prof <= 3) {
			let bank_off = (q < 16) ? 0 : ((q < 24) ? 3 : 6);
			let bulk_idx = (prof < 3) ? (prof + 1) : 3;
			q_prof = bank_off + prof;
			q_bulk = bank_off + bulk_idx;
		}
		if (f[0] != q_bulk || f[1] != q_bulk ||
		    f[2] != q_prof || f[3] != q_prof || f[4] != q_prof ||
		    f[5] != 0 || f[6] != 0 || f[7] != 0)
			return false;
	}
	return true;
};

export function build_mirror_commands(enabled, global_sec) {
	global_sec = global_sec || {};
	let mir_en = enabled && is_truthy(global_sec.mirror_enabled ?? '0');
	if (!mir_en)
		return ['disable'];
	let port = parse_uint(global_sec.mirror_port ?? '1', 0, 63) ?? 1;
	if (port >= 16 && port <= 23)
		return ['disable'];
	let len = parse_uint(global_sec.mirror_len ?? '2048', 64, 4095) ?? 2048;
	let mode = (global_sec.mirror_mode == 'selective') ? 'selective' : 'global';
	return [`mode ${mode}`, `len ${len}`, `port ${port}`];
};

export function parse_tunnel(text) {
	let out = {
		available: false,
		ready: false,
		dual_hdr: false,
		ecn_check: false,
		sixrd_remap: false,
		sixrd_pre: 0,
		sixrd_suf: 0,
		mapt_pre: 0,
		mapt_fmr: 0,
		mapt_drf: 0,
		vxlan_sport_min: 49152,
		vxlan_sport_max: 65535,
		vxlan_dport0: 4789,
		last: '',
		content_used: 0,
		content_max: 16,
		control_used: 0,
		control_max: 16,
		fmr_used: 0,
		fmr_max: 3,
		l2tp_slots: 0,
		pptp_slots: 0,
		eif_used: 0,
		eif_refs: 0,
		content_items: [],
		control_items: [],
		fmr_items: [],
		eif_items: []
	};
	if (text == null) {
		out.supported = false;
		out.reason = UNSUPPORTED_ASIC_REASON;
		return out;
	}
	out.available = true;

	let content_by_idx = {};
	let control_by_idx = {};
	let fmr_by_idx = {};

	for (let raw_line in split(text, '\n')) {
		let line = trim(raw_line);
		if (line == '')
			continue;

		let hm2 = match(line, /^ready=([01])\s+dual_hdr=([01])\s+ecn_check=([01])\s+6rd_remap=([01])\(pre=([0-9]+),suf=([0-9]+)\)\s+mapt=\(pre=([0-9]+),fmr=([0-9]+),drf=([0-9]+)\)\s+vxlan_sport=([0-9]+)\.\.([0-9]+)\s+vxlan_dport0=([0-9]+)\s+last:\s*(.*)$/);
		if (hm2 != null) {
			out.ready = hm2[1] == '1';
			out.dual_hdr = hm2[2] == '1';
			out.ecn_check = hm2[3] == '1';
			out.sixrd_remap = hm2[4] == '1';
			out.sixrd_pre = +hm2[5];
			out.sixrd_suf = +hm2[6];
			out.mapt_pre = +hm2[7];
			out.mapt_fmr = +hm2[8];
			out.mapt_drf = +hm2[9];
			out.vxlan_sport_min = +hm2[10];
			out.vxlan_sport_max = +hm2[11];
			out.vxlan_dport0 = +hm2[12];
			out.last = trim(hm2[13]);
			continue;
		}
		let hm = match(line, /^ready=([01])\s+last:\s*(.*)$/);
		if (hm != null) {
			out.ready = hm[1] == '1';
			out.last = trim(hm[2]);
			continue;
		}

		let sm = match(line, /^(content|control|fmr)\[([0-9]+)\]:\s+owner=([0-9]+)\s+type=([0-9]+)\(([^)]*)\)\s+(allocated|free)$/);
		if (sm != null) {
			if (sm[6] != 'allocated')
				continue;
			let rec = {
				table: sm[1],
				idx: +sm[2],
				owner: +sm[3],
				type_id: +sm[4],
				type_name: sm[5],
				raw: ''
			};
			if (sm[1] == 'content') {
				out.content_used++;
				push(out.content_items, rec);
				content_by_idx[rec.idx] = rec;
			} else if (sm[1] == 'control') {
				out.control_used++;
				push(out.control_items, rec);
				control_by_idx[rec.idx] = rec;
				if (rec.type_name == 'l2tp')
					out.l2tp_slots++;
				else if (rec.type_name == 'pptp')
					out.pptp_slots++;
			} else {
				out.fmr_used++;
				push(out.fmr_items, rec);
				fmr_by_idx[rec.idx] = rec;
			}
			continue;
		}

		let dm = match(line, /^(content|control|fmr)\s+([0-9]+)\s+owner=[0-9]+\s+type=[0-9]+\([^)]*\)\s+(.*)$/);
		if (dm != null) {
			let idx = +dm[2];
			let map_tbl = dm[1] == 'content' ? content_by_idx : (dm[1] == 'control' ? control_by_idx : fmr_by_idx);
			if (exists(map_tbl, idx))
				map_tbl[idx].raw = trim(dm[3]);
			continue;
		}

		let em = match(line, /^hash\s+([0-9]+):\s+phys=\s*([0-9]+)\s+used=([01])\s+refs=([0-9]+)\s+param=([0-9a-fA-F]+)$/);
		if (em != null && em[3] == '1') {
			let refs = +em[4];
			out.eif_used++;
			out.eif_refs += refs;
			push(out.eif_items, {
				hash: +em[1],
				phys: +em[2],
				refs,
				param: em[5]
			});
		}
	}
	return out;
};

export function parse_crypto_debug(text) {
	let out = {
		available: false,
		rev: null,
		clk_hz: 0,
		clk_mhz: null,
		key_slots: 0,
		pe_owned: false,
		zero_copy: false,
		use_irq: true,
		prio: 150,
		mode: 'hybrid',
		min_hw_bytes: 4096,
		max_hw_queue: 2,
		inflight: 0,
		ops_cbc: 0,
		ops_gcm: 0,
		ops_sg: 0,
		ops_bounce: 0,
		ops_pe_fallback: 0,
		ops_small_cpu: 0,
		ops_overflow_cpu: 0,
		ops_cpu_bypass: 0,
		kat: null,
		kat_us: 0,
		bench_clk_mhz: null,
		tls13_16385: null,
		bench: []
	};
	if (text == null) {
		out.supported = false;
		out.reason = UNSUPPORTED_ASIC_REASON;
		return out;
	}
	out.available = true;
	for (let line in split(text, '\n')) {
		let s = trim(line);
		let m1 = match(s, /^rev=(0x[0-9a-fA-F]+)\s+clk_hz=([0-9]+)\s+clk_mhz=([0-9]+)\s+key_slots=([0-9]+)\s+pe_owned=([01])\s+zero_copy=([01])\s+use_irq=([01])(\s+prio=([0-9]+))?/);
		if (m1 != null) {
			out.rev = m1[1];
			out.clk_hz = +m1[2];
			out.clk_mhz = +m1[3];
			out.key_slots = +m1[4];
			out.pe_owned = m1[5] == '1';
			out.zero_copy = m1[6] == '1';
			out.use_irq = m1[7] == '1';
			if (m1[9] != null && m1[9] != '')
				out.prio = +m1[9];
			continue;
		}
		let mm = match(s, /^mode=([a-z]+)\s+min_hw_bytes=([0-9]+)\s+max_hw_queue=([0-9]+)\s+inflight=(-?[0-9]+)/);
		if (mm != null) {
			out.mode = mm[1];
			out.min_hw_bytes = +mm[2];
			out.max_hw_queue = +mm[3];
			out.inflight = +mm[4];
			continue;
		}
		let m2 = match(s, /^ops_cbc=([0-9]+)\s+ops_gcm=([0-9]+)\s+ops_sg=([0-9]+)\s+ops_bounce=([0-9]+)\s+ops_pe_fallback=([0-9]+)(\s+ops_small_cpu=([0-9]+)\s+ops_overflow_cpu=([0-9]+)\s+ops_cpu_bypass=([0-9]+))?/);
		if (m2 != null) {
			out.ops_cbc = +m2[1];
			out.ops_gcm = +m2[2];
			out.ops_sg = +m2[3];
			out.ops_bounce = +m2[4];
			out.ops_pe_fallback = +m2[5];
			if (m2[7] != null && m2[7] != '') {
				out.ops_small_cpu = +m2[7];
				out.ops_overflow_cpu = +m2[8];
				out.ops_cpu_bypass = +m2[9];
			}
			continue;
		}
		let m3 = match(s, /^kat=([a-z]+)\s+kat_us=([0-9]+)/);
		if (m3 != null) {
			out.kat = m3[1];
			out.kat_us = +m3[2];
			continue;
		}
		let m4 = match(s, /^bench_clk_mhz=([0-9]+)\s+tls13_16385=([a-z]+)/);
		if (m4 != null) {
			out.bench_clk_mhz = +m4[1];
			out.tls13_16385 = m4[2];
			continue;
		}
		let m5 = match(s, /^bench\s+size=([0-9]+)\s+hw_poll_kbps=([0-9]+)\s+hw_irq_kbps=([0-9]+)\s+cpu_ce_kbps=([0-9]+)\s+ok=([01])/);
		if (m5 != null) {
			push(out.bench, {
				size: +m5[1],
				hw_poll_kbps: +m5[2],
				hw_irq_kbps: +m5[3],
				cpu_ce_kbps: +m5[4],
				ok: m5[5] == '1'
			});
		}
	}
	return out;
};

export function parse_pie(text) {
	let out = {
		available: false,
		mode: 'wred',
		cm_selection: false,
		wred_en: false,
		ecn: false,
		aqm_set: '0x00000000',
		aqm_mid: 0,
		aqm_big: 0,
		port_en: [],
		pools: [],
		voqs: [],
		maps: []
	};
	if (text == null) {
		out.supported = false;
		out.reason = UNSUPPORTED_ASIC_REASON;
		return out;
	}
	out.available = true;
	for (let line in split(text, '\n')) {
		let s = trim(line);
		let mh = match(s, /^mode=([a-z]+)\s+cm_selection=([01])\s+wred_en=([01])\s+ecn=([01])\s+aqm_set=(0x[0-9a-fA-F]+)\s+aqm_mid=([0-9]+)\s+aqm_big=([0-9]+)/);
		if (mh != null) {
			out.mode = mh[1];
			out.cm_selection = mh[2] == '1';
			out.wred_en = mh[3] == '1';
			out.ecn = mh[4] == '1';
			out.aqm_set = mh[5];
			out.aqm_mid = +mh[6];
			out.aqm_big = +mh[7];
			continue;
		}
		let mp = match(s, /^port_en=(.+)$/);
		if (mp != null) {
			out.port_en = split(trim(mp[1]), /\s+/);
			continue;
		}
		let mpl = match(s, /^pool\[([0-9]+)\]\s+buff=([0-9]+)\s+a=([0-9]+)\s+b=([0-9]+)\s+dp_ceil=(0x[0-9a-fA-F]+)\s+burst_us=([0-9]+)\s+mean_log2=([0-9]+)\s+qfull=([0-9]+)\s+qstate=(0x[0-9a-fA-F]+)/);
		if (mpl != null) {
			push(out.pools, {
				pool: +mpl[1], buff: +mpl[2], a: +mpl[3], b: +mpl[4],
				dp_ceil: mpl[5], burst_us: +mpl[6], mean_log2: +mpl[7], qfull: +mpl[8], qstate: mpl[9]
			});
			continue;
		}
		let mv = match(s, /^voq\[\s*([0-9]+)\]\s+state=([A-Z]+)\s+target_us=([0-9]+)\s+svc_bps=([0-9]+)\s+peak_bps=([0-9]+)\s+qdelay_us=([0-9]+)\s+accu_bytes=([0-9]+)/);
		if (mv != null) {
			push(out.voqs, {
				voq: +mv[1], state: mv[2], target_us: +mv[3],
				svc_bps: +mv[4], peak_bps: +mv[5], qdelay_us: +mv[6], accu_bytes: +mv[7]
			});
			continue;
		}
		let mm = match(s, /^map\s+lpid=([0-9]+)\s+cos=([0-9]+)\s+pie_voq=([0-9]+)/);
		if (mm != null)
			push(out.maps, { lpid: +mm[1], cos: +mm[2], pie_voq: +mm[3] });
	}
	return out;
};

export function parse_cls(text) {
	let out = { available: false, wan_used: 0, wan_max: 112, lan_used: 0, lan_max: 112, rules: [] };
	if (text == null) {
		out.supported = false;
		out.reason = UNSUPPORTED_ASIC_REASON;
		return out;
	}
	out.available = true;
	for (let line in split(text, '\n')) {
		let s = trim(line);
		let mh = match(s, /^wan_rows=([0-9]+)\/([0-9]+)\s+lan_rows=([0-9]+)\/([0-9]+)/);
		if (mh != null) {
			out.wan_used = +mh[1]; out.wan_max = +mh[2];
			out.lan_used = +mh[3]; out.lan_max = +mh[4];
			continue;
		}
		if (substr(s, 0, 5) == 'rule ') {
			let rec = { raw: s };
			for (let tok in split(substr(s, 5), /\s+/)) {
				let kv = match(tok, /^([a-z0-9_]+)=(.+)$/);
				if (kv != null) rec[kv[1]] = kv[2];
			}
			push(out.rules, rec);
		}
	}
	return out;
};

export function parse_storm(text) {
	let out = { available: false, bypass_l2fe: false, l2te_pol_en: false, l2te_pm_en: false, l2_storm: [], l3_storm: [], agr_storm: [] };
	if (text == null) {
		out.supported = false;
		out.reason = UNSUPPORTED_ASIC_REASON;
		return out;
	}
	out.available = true;
	let sec = '';
	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == 'l2_storm:' || s == 'l3_storm:' || s == 'agr_storm:') { sec = s; continue; }
		let mh = match(s, /^storm:\s*bypass_l2fe=([01])\s+l2te_pol_en=([01])\s+l2te_pm_en=([01])/);
		if (mh != null) {
			out.bypass_l2fe = mh[1] == '1';
			out.l2te_pol_en = mh[2] == '1';
			out.l2te_pm_en = mh[3] == '1';
			continue;
		}
		if (sec == 'l2_storm:') {
			let m = match(s, /^port=([0-9]+)\s+type=([a-z_]+)\s+slot=([0-9]+)\s+rate=([0-9]+)\s+mode=([a-z]+)\s+burst=([0-9]+)\s+total_pkt=([0-9]+)\s+drop_pkt=([0-9]+)\s+drop_bytes=([0-9]+)/);
			if (m != null)
				push(out.l2_storm, { port: +m[1], type: m[2], slot: +m[3], rate: +m[4], mode: m[5], burst: +m[6], total_pkt: +m[7], drop_pkt: +m[8], drop_bytes: +m[9] });
		} else if (sec == 'l3_storm:') {
			let m = match(s, /^slot=([0-9]+)\s+rate=([0-9]+)\s+mode=([a-z]+)\s+burst=([0-9]+)\s+total_pkt=([0-9]+)\s+drop_pkt=([0-9]+)\s+drop_bytes=([0-9]+)/);
			if (m != null)
				push(out.l3_storm, { slot: +m[1], rate: +m[2], mode: m[3], burst: +m[4], total_pkt: +m[5], drop_pkt: +m[6], drop_bytes: +m[7] });
		} else if (sec == 'agr_storm:') {
			let m = match(s, /^grp=([0-9]+)\s+rate=([0-9]+)\s+mode=([a-z]+)\s+burst=([0-9]+)\s+total_pkt=([0-9]+)\s+drop_pkt=([0-9]+)\s+drop_bytes=([0-9]+)/);
			if (m != null)
				push(out.agr_storm, { grp: +m[1], rate: +m[2], mode: m[3], burst: +m[4], total_pkt: +m[5], drop_pkt: +m[6], drop_bytes: +m[7] });
		}
	}
	return out;
};

export function parse_specpkt(text) {
	let out = { available: false, arp_filter: false, arp_ip: '0.0.0.0', arp_mask: '0.0.0.0', last_l2_type: 0, l2_spcl: [], l3_spcl: [] };
	if (text == null) {
		out.supported = false;
		out.reason = UNSUPPORTED_ASIC_REASON;
		return out;
	}
	out.available = true;
	let sec = '';
	for (let line in split(text, '\n')) {
		let s = trim(line);
		if (s == 'l2_spcl:' || s == 'l3_spcl:') { sec = s; continue; }
		let mh = match(s, /^specpkt:\s*arp_filter=([01])\s+arp_ip=([^\s]+)\s+arp_mask=([^\s]+)\s+last_l2_type=([0-9]+)/);
		if (mh != null) {
			out.arp_filter = mh[1] == '1';
			out.arp_ip = mh[2];
			out.arp_mask = mh[3];
			out.last_l2_type = +mh[4];
			continue;
		}
		if (sec == 'l2_spcl:' && substr(s, 0, 4) == 'spb=') {
			push(out.l2_spcl, s);
		} else if (sec == 'l3_spcl:' && substr(s, 0, 4) == 'tbl=') {
			push(out.l3_spcl, s);
		}
	}
	return out;
};

export function parse_l2_cls(text) {
	let out = { available: false, rules: [] };
	if (text == null) {
		out.supported = false;
		out.reason = UNSUPPORTED_ASIC_REASON;
		return out;
	}
	out.available = true;
	for (let line in split(text, '\n')) {
		let s = trim(line);
		let m = match(s, /^slot=([0-9]+)\s+(.*)$/);
		if (m != null)
			push(out.rules, { slot: +m[1], raw: s, desc: m[2] });
	}
	return out;
};

export function parse_pfc(text) {
	let out = { available: false, unsupported: false, qbb_tx: false, qbb_rx: false, pause_tx: false, pause_rx: false, raw: null };
	if (text == null) {
		out.unsupported = true;
		out.supported = false;
		out.reason = UNSUPPORTED_ASIC_REASON;
		return out;
	}
	if (index(text, 'unsupported') >= 0) {
		out.unsupported = true;
		return out;
	}
	let m = match(trim(text), /qbb_tx=([01])\s+qbb_rx=([01])\s+pause_tx=([01])\s+pause_rx=([01])\s+raw=(0x[0-9a-fA-F]+)/);
	if (m == null)
		return out;
	out.available = true;
	out.qbb_tx = m[1] == '1';
	out.qbb_rx = m[2] == '1';
	out.pause_tx = m[3] == '1';
	out.pause_rx = m[4] == '1';
	out.raw = m[5];
	return out;
};

/* =========================================================================
 * Airoha AN7581 / AN7583 Native Hardware Telemetry & Policy Helpers
 * ========================================================================= */

/**
 * Parse /proc/net/airoha_qos_stats exported by kmod-airoha-ifc-qos.
 */
export function parse_airoha_qos_stats(text) {
	let out = {
		available: false,
		engine: 'airoha_ifc_qos',
		vip_slots: 0,
		fe_vip_slots: 0,
		user_slots: 0,
		host_slots: 32,
		hosts_used: 0,
		dpi_rules_used: 0,
		shaper_count: 0,
		omci_gem: null,
		shapers: [],
		dpi_rules: [],
		ifc_slots: []
	};
	if (text == null || trim(text) == '')
		return out;
	out.available = true;
	for (let raw in split(text, '\n')) {
		let s = trim(raw);
		if (s == '')
			continue;
		if (substr(s, 0, 7) == 'engine=') {
			for (let tok in split(s, /\s+/)) {
				let eq = index(tok, '=');
				if (eq <= 0)
					continue;
				let k = substr(tok, 0, eq);
				let v = substr(tok, eq + 1);
				if (k == 'engine') out.engine = v;
				else if (k == 'vip_slots') out.vip_slots = +v;
				else if (k == 'fe_vip_slots') out.fe_vip_slots = +v;
				else if (k == 'user_slots') out.user_slots = +v;
				else if (k == 'host_slots') out.host_slots = +v;
				else if (k == 'hosts_used') out.hosts_used = +v;
				else if (k == 'dpi_rules_used') out.dpi_rules_used = +v;
				else if (k == 'shaper_count') out.shaper_count = +v;
				else if (k == 'omci_gem') out.omci_gem = v;
			}
			continue;
		}
		let ms = match(s, /^shaper\s+ch=([0-9]+)\s+bps=([0-9]+)/);
		if (ms != null) {
			push(out.shapers, { channel: +ms[1], bps: +ms[2] });
			continue;
		}
		let md = match(s, /^dpi_rule\s+idx=([0-9]+)\s+app=(\S+)\s+slot=([0-9]+)\s+mib=([0-9]+)\s+dscp=([0-9]+)\s+rate_kbps=([0-9]+)/);
		if (md != null) {
			push(out.dpi_rules, {
				idx: +md[1],
				app: md[2],
				slot: +md[3],
				mib: +md[4],
				dscp: +md[5],
				rate_kbps: +md[6]
			});
			continue;
		}
		let mi = match(s, /^ifc_slot=([0-9]+)\s+role=(\S+)\s+used=([0-9]+)\s+packets=([0-9]+)\s+bytes=([0-9]+)/);
		if (mi != null) {
			push(out.ifc_slots, {
				slot: +mi[1],
				role: mi[2],
				used: +mi[3] > 0,
				packets: +mi[4],
				bytes: +mi[5]
			});
		}
	}
	return out;
};

/**
 * Parse /proc/net/airoha_qos_hosts into hostpol-compatible structure.
 */
export function parse_airoha_qos_hosts(text) {
	let out = {
		available: false,
		backend: 'airoha_qos_hosts',
		entries_used: 0,
		entries_max: 32,
		vmeters_used: 0,
		vmeters_max: 32,
		items: []
	};
	if (text == null)
		return out;
	out.available = true;
	for (let raw in split(text, '\n')) {
		let s = trim(raw);
		if (s == '')
			continue;
		let m = match(s, /^slot=([0-9]+)\s+mac=([0-9a-fA-F:]+)\s+up_kbps=([0-9]+)\s+down_kbps=([0-9]+)\s+tx_packets=([0-9]+)\s+tx_bytes=([0-9]+)\s+rx_packets=([0-9]+)\s+rx_bytes=([0-9]+)/);
		if (m == null)
			continue;
		let mac = normalize_mac(m[2]) || lc(m[2]);
		let up_kbps = +m[3];
		let down_kbps = +m[4];
		push(out.items, {
			idx: +m[1],
			mac: mac,
			ingress_kbps: up_kbps,
			egress_kbps: down_kbps,
			ingress_vm: +m[1],
			egress_vm: +m[1],
			ingress_pol1: null,
			egress_pol1: null,
			tx_packets: +m[5],
			tx_bytes: +m[6],
			rx_packets: +m[7],
			rx_bytes: +m[8],
			last_delta_in: 0,
			last_delta_out: 0
		});
	}
	out.entries_used = length(out.items);
	out.vmeters_used = length(out.items);
	return out;
};

/**
 * Parse /proc/net/airoha_ppe_srcmac exported by kmod-airoha-ppe-ext.
 */
export function parse_airoha_ppe_srcmac(text) {
	let out = { available: false, entries: [] };
	if (text == null)
		return out;
	out.available = true;
	for (let raw in split(text, '\n')) {
		let s = trim(raw);
		let m = match(s, /^mac=([0-9a-fA-F:]+)\s+wan=(\S+)/);
		if (m == null)
			continue;
		let mac = normalize_mac(m[1]) || lc(m[1]);
		push(out.entries, { mac: mac, wan: m[2] });
	}
	return out;
};

/**
 * Read live Airoha EIP-93 crypto engine telemetry from sysfs, /proc/crypto, and /proc/interrupts.
 */
export function parse_airoha_eip93(sysfs_dir, proc_crypto_text, proc_irq_text) {
	let base = sysfs_dir || '/sys/bus/platform/devices/1fb70000.crypto';
	let kat_raw = readfile(base + '/kat_passed');
	let enc_raw = readfile(base + '/ops_enc');
	let dec_raw = readfile(base + '/ops_dec');
	let tmo_raw = readfile(base + '/timeouts');
	let sysfs_ok = kat_raw != null || enc_raw != null || dec_raw != null || tmo_raw != null;

	let kat_s = kat_raw != null ? trim(kat_raw) : null;
	let kat_passed = kat_s == '1' || lc(kat_s || '') == 'pass' || lc(kat_s || '') == 'passed';
	let ops_enc = enc_raw != null ? (parse_uint(enc_raw, 0) ?? 0) : 0;
	let ops_dec = dec_raw != null ? (parse_uint(dec_raw, 0) ?? 0) : 0;
	let timeouts = tmo_raw != null ? (parse_uint(tmo_raw, 0) ?? 0) : 0;

	let algos = [];
	let hw_algos = [];
	let sw_algos = [];
	if (proc_crypto_text != null) {
		let cur = null;
		let wanted = {
			'ecb-aes-eip93': true,
			'cbc-aes-eip93': true,
			'ctr-aes-eip93': true,
			'gcm-aes-eip93': true,
			'ecb-aes-ce': true,
			'cbc-aes-ce': true,
			'ctr-aes-ce': true,
			'gcm-aes-ce': true,
			'aes-neonbs': true
		};
		let push_cur = () => {
			if (cur == null || !cur.driver)
				return;
			let is_hw = index(cur.driver, 'eip93') >= 0;
			let is_ce = index(cur.driver, '-aes-ce') >= 0 || index(cur.driver, 'neonbs') >= 0;
			if (!is_hw && !is_ce && !wanted[cur.driver])
				return;
			let rec = {
				name: cur.name || cur.driver,
				driver: cur.driver,
				type: cur.type || '',
				priority: cur.priority || 0,
				selftest: cur.selftest || '',
				hw_engine: is_hw
			};
			push(algos, rec);
			if (is_hw) push(hw_algos, rec);
			else push(sw_algos, rec);
		};
		for (let raw in split(proc_crypto_text, '\n')) {
			let s = trim(raw);
			if (s == '') {
				push_cur();
				cur = null;
				continue;
			}
			let m = match(s, /^([a-z0-9_]+)\s*:\s*(.*)$/);
			if (m == null)
				continue;
			if (cur == null) cur = {};
			if (m[1] == 'name') cur.name = trim(m[2]);
			else if (m[1] == 'driver') cur.driver = trim(m[2]);
			else if (m[1] == 'type') cur.type = trim(m[2]);
			else if (m[1] == 'priority') cur.priority = +(trim(m[2]) || 0);
			else if (m[1] == 'selftest') cur.selftest = trim(m[2]);
		}
		push_cur();
	}

	let irqs = [];
	let irq_total = 0;
	if (proc_irq_text != null) {
		for (let raw in split(proc_irq_text, '\n')) {
			let lc_line = lc(raw);
			if (index(lc_line, 'eip93') < 0 && index(lc_line, '1fb70000.crypto') < 0 && index(lc_line, 'crypto') < 0)
				continue;
			let parts = split(trim(raw), /\s+/);
			if (length(parts) < 2)
				continue;
			let irq_id = replace(parts[0], /:$/, '');
			let sum = 0;
			for (let i = 1; i < length(parts); i++) {
				if (match(parts[i], /^[0-9]+$/) != null)
					sum += +parts[i];
				else
					break;
			}
			irq_total += sum;
			push(irqs, { irq: irq_id, count: sum, line: trim(raw) });
		}
	}

	let available = sysfs_ok || length(hw_algos) > 0;
	return {
		available: available,
		supported: available,
		engine: available ? 'airoha_eip93' : null,
		device: base,
		mode: available ? 'hw' : 'sw',
		kat: kat_s != null ? (kat_passed ? 'pass' : kat_s) : (available ? 'unknown' : null),
		kat_passed: kat_passed,
		ops_enc: ops_enc,
		ops_dec: ops_dec,
		ops_cbc: ops_enc + ops_dec,
		ops_gcm: 0,
		ops_sg: 0,
		timeouts: timeouts,
		inflight: 0,
		irq_total: irq_total,
		irqs: irqs,
		algorithms: algos,
		hw_algos: hw_algos,
		sw_algos: sw_algos
	};
};

function fmt_nft_rate_limit(kbps) {
	if (kbps <= 0)
		return null;
	if (kbps >= 8) {
		let kbytes = kbps >> 3;
		let burst = kbytes * 2;
		if (burst < 16) burst = 16;
		return `limit rate over ${kbytes} kbytes/second burst ${burst} kbytes`;
	}
	let bps = kbps * 125;
	return `limit rate over ${bps} bytes/second burst 4096 bytes`;
}

/**
 * Build inet fw4 chain rules for software/nftables per-host rate limiting on Airoha.
 * Upload matches ether saddr; download matches resolved ip/ip6 daddr from ip_map.
 */
export function build_host_limit_nft_chain(enabled, host_sections, now_tm, ip_map) {
	if (!enabled || type(host_sections) != 'array')
		return [];
	let lines = [];
	for (let sec in host_sections) {
		let norm = normalize_host_rule(sec, now_tm);
		if (norm == null || !norm.effective_active || norm.action == 'block' || norm.mac == '')
			continue;
		if (norm.ingress_kbps > 0) {
			let lim = fmt_nft_rate_limit(norm.ingress_kbps);
			if (lim != null)
				push(lines, `\t\tether saddr ${norm.mac} ${lim} counter drop comment "airoha-qos:hlim:in:${norm.mac}"`);
		}
		if (norm.egress_kbps > 0 && type(ip_map) == 'object') {
			let ips = ip_map[norm.mac];
			let lim = fmt_nft_rate_limit(norm.egress_kbps);
			if (lim != null && type(ips) == 'array') {
				for (let raw_ip in ips) {
					let nip = normalize_ip(raw_ip);
					if (nip == null)
						continue;
					let expr = nip.family == 'ip6' ? `ip6 daddr ${nip.value}` : `ip daddr ${nip.value}`;
					push(lines, `\t\t${expr} ${lim} counter drop comment "airoha-qos:hlim:out:${norm.mac}"`);
				}
			}
		}
	}
	return lines;
};

/**
 * Build inet fw4 chain rules for software/nftables DoS protection on Airoha.
 * Hooks at priority filter - 10 (after conntrack) so ct state works reliably.
 */
export function build_dos_nft_chain(enabled, global_sec) {
	global_sec = global_sec || {};
	if (!enabled || !is_truthy(global_sec.dos_enabled ?? '0'))
		return [];
	let disabled_raw = global_sec.dos_disabled_types;
	let disabled_set = {};
	if (type(disabled_raw) == 'array') {
		for (let item in disabled_raw)
			disabled_set[trim('' + item)] = true;
	} else if (type(disabled_raw) == 'string' && trim(disabled_raw) != '') {
		for (let item in split(trim(disabled_raw), /[ ,\t]+/)) {
			if (item != '')
				disabled_set[item] = true;
		}
	}
	let icmp_th = parse_uint(global_sec.dos_icmp_th, 1, 65535) ?? DOS_DEFAULT_ICMP_TH;
	let fin_th = parse_uint(global_sec.dos_fin_th, 1, 65535) ?? DOS_DEFAULT_FIN_TH;
	let syn_th = parse_uint(global_sec.dos_syn_th, 1, 65535) ?? DOS_DEFAULT_SYN_TH;
	let lines = [];

	if (!exists(disabled_set, 'null_scan'))
		push(lines, `\t\ttcp flags & (fin|syn|rst|psh|ack|urg) == 0 counter drop comment "airoha-qos:dos:null_scan"`);
	if (!exists(disabled_set, 'xma_scan'))
		push(lines, `\t\ttcp flags & (fin|psh|urg) == (fin|psh|urg) counter drop comment "airoha-qos:dos:xma_scan"`);
	if (!exists(disabled_set, 'syn_fin_scan'))
		push(lines, `\t\ttcp flags & (syn|fin) == (syn|fin) counter drop comment "airoha-qos:dos:syn_fin_scan"`);
	if (!exists(disabled_set, 'blat_attacks'))
		push(lines, `\t\ttcp flags & (syn|rst) == (syn|rst) counter drop comment "airoha-qos:dos:blat_attacks"`);
	if (!exists(disabled_set, 'icmp_fragment'))
		push(lines, `\t\tip protocol icmp ip frag-off & 0x1fff != 0 counter drop comment "airoha-qos:dos:icmp_fragment"`);
	if (!exists(disabled_set, 'syn_flood'))
		push(lines, `\t\ttcp flags & (fin|syn|rst|ack) == syn ct state new limit rate over ${syn_th}/second burst ${syn_th} packets counter drop comment "airoha-qos:dos:syn_flood"`);
	if (!exists(disabled_set, 'fin_flood'))
		push(lines, `\t\ttcp flags & (fin|syn|rst|ack) == fin limit rate over ${fin_th}/second burst ${fin_th} packets counter drop comment "airoha-qos:dos:fin_flood"`);
	if (!exists(disabled_set, 'icmp_flood'))
		push(lines, `\t\tip protocol icmp icmp type echo-request limit rate over ${icmp_th}/second burst ${icmp_th} packets counter drop comment "airoha-qos:dos:icmp_flood"`);
	if (!exists(disabled_set, 'icmp_flood'))
		push(lines, `\t\tip6 nexthdr icmpv6 icmpv6 type echo-request limit rate over ${icmp_th}/second burst ${icmp_th} packets counter drop comment "airoha-qos:dos:icmpv6_flood"`);
	return lines;
};

/* =========================================================================
 * Airoha DPI Meter, Host Limiter, MT7530 Hardware Mirror & nftables DoS
 * ========================================================================= */

/**
 * Parse /proc/airoha_dpi/group_stats exported by kmod-airoha-dpi.
 * Returns an audit_mib-compatible object with both `groups` (sorted by bytes)
 * and `items` (sorted by grp slot).
 */
export function parse_dpi_group_stats(text) {
	if (text == null || trim('' + text) == '')
		return {
			available: false,
			enabled: false,
			backend: 'airoha_dpi_meter',
			hw_acnt: false,
			rate_limited: 0,
			rate_limited_groups: 0,
			groups: [],
			items: [],
			by_grp: {},
			by_label: {},
			total_ul_bytes: 0,
			total_dl_bytes: 0,
			total_bytes: 0,
			total_pkts: 0,
			total_drop_pkts: 0
		};

	let out = {
		available: true,
		enabled: false,
		backend: 'airoha_dpi_meter',
		hw_acnt: false,
		group64: false,
		policer_ready: false,
		pm_ready: false,
		pol2_cfg: false,
		pol1_dummy: false,
		rate_limited: 0,
		rate_limited_groups: 0,
		groups: [],
		items: [],
		by_grp: {},
		by_label: {},
		total_ul_bytes: 0,
		total_dl_bytes: 0,
		total_bytes: 0,
		total_pkts: 0,
		total_drop_pkts: 0
	};
	let saw_header = false;

	for (let raw in split('' + text, '\n')) {
		let s = trim(raw);
		if (s == '')
			continue;
		if (substr(s, 0, 7) == 'engine=') {
			saw_header = true;
			for (let tok in split(s, /\s+/)) {
				let eq = index(tok, '=');
				if (eq <= 0)
					continue;
				let k = substr(tok, 0, eq);
				let v = substr(tok, eq + 1);
				if (k == 'engine' && v != '')
					out.backend = v;
				else if (k == 'hw_acnt')
					out.hw_acnt = (v == '1');
				else if (k == 'enabled')
					out.enabled = (v == '1');
				else if (k == 'active_rates')
					out.rate_limited = +v;
			}
			if (out.backend == 'airoha_qdma_acnt')
				out.hw_acnt = true;
			continue;
		}
		if (substr(s, 0, 4) != 'grp=')
			continue;

		let rec = {
			grp: 0,
			pol2_ul: 0,
			pol2_dl: 0,
			ul_pkts: 0,
			ul_bytes: 0,
			ul_drops: 0,
			ul_drop: 0,
			dl_pkts: 0,
			dl_bytes: 0,
			dl_drops: 0,
			dl_drop: 0,
			ul_kbps: 0,
			dl_kbps: 0,
			pkts: 0,
			bytes: 0,
			drops: 0,
			total_pkts: 0,
			total_bytes: 0,
			drop_pkts: 0,
			label: ''
		};
		for (let tok in split(s, /\s+/)) {
			let eq = index(tok, '=');
			if (eq <= 0)
				continue;
			let k = substr(tok, 0, eq);
			let v = substr(tok, eq + 1);
			if (k == 'grp') rec.grp = +v;
			else if (k == 'label') rec.label = (v == '-' ? '' : v);
			else if (k == 'ul_kbps') rec.ul_kbps = +v;
			else if (k == 'dl_kbps') rec.dl_kbps = +v;
			else if (k == 'ul_pkts') rec.ul_pkts = +v;
			else if (k == 'ul_bytes') rec.ul_bytes = +v;
			else if (k == 'ul_drops' || k == 'ul_drop') { rec.ul_drops = +v; rec.ul_drop = +v; }
			else if (k == 'dl_pkts') rec.dl_pkts = +v;
			else if (k == 'dl_bytes') rec.dl_bytes = +v;
			else if (k == 'dl_drops' || k == 'dl_drop') { rec.dl_drops = +v; rec.dl_drop = +v; }
		}
		if (rec.grp < 1 || rec.grp > 31)
			continue;

		rec.pkts = rec.ul_pkts + rec.dl_pkts;
		rec.bytes = rec.ul_bytes + rec.dl_bytes;
		rec.drops = rec.ul_drops + rec.dl_drops;
		rec.total_pkts = rec.pkts;
		rec.total_bytes = rec.bytes;
		rec.drop_pkts = rec.drops;
		out.total_ul_bytes += rec.ul_bytes;
		out.total_dl_bytes += rec.dl_bytes;
		out.total_bytes += rec.total_bytes;
		out.total_pkts += rec.total_pkts;
		out.total_drop_pkts += rec.drop_pkts;
		if (rec.ul_kbps > 0 || rec.dl_kbps > 0)
			out.rate_limited_groups++;
		push(out.groups, rec);
		push(out.items, rec);
		out.by_grp['' + rec.grp] = rec;
		if (rec.label != '')
			out.by_label[rec.label] = rec;
	}

	if (!saw_header && length(out.groups) == 0) {
		out.available = false;
		return out;
	}
	if (out.rate_limited == 0 && out.rate_limited_groups > 0)
		out.rate_limited = out.rate_limited_groups;
	sort(out.groups, (a, b) => b.total_bytes != a.total_bytes ? (b.total_bytes - a.total_bytes) : (a.grp - b.grp));
	sort(out.items, (a, b) => a.grp - b.grp);
	return out;
};

/**
 * Parse /proc/airoha_dpi/host_limits exported by kmod-airoha-dpi into a
 * hostpol-compatible structure. `tx` = host upload (router ingress),
 * `rx` = host download (router egress).
 */
export function parse_dpi_host_limits(text) {
	let out = {
		available: false,
		backend: 'airoha_dpi_host_limit',
		entries_used: 0,
		entries_max: HOSTPOL_MAX_ENTRIES,
		vmeters_used: 0,
		vmeters_max: HOSTPOL_MAX_VMETERS,
		items: []
	};
	if (text == null || trim('' + text) == '')
		return out;

	let saw_header = false;
	for (let raw in split('' + text, '\n')) {
		let s = trim(raw);
		if (s == '')
			continue;
		if (substr(s, 0, 7) == 'engine=') {
			saw_header = true;
			for (let tok in split(s, /\s+/)) {
				let eq = index(tok, '=');
				if (eq <= 0)
					continue;
				let k = substr(tok, 0, eq);
				let v = substr(tok, eq + 1);
				if (k == 'max') {
					let mv = +v;
					if (mv > 0)
						out.entries_max = mv;
				}
				else if (k == 'count')
					out.entries_used = +v;
			}
			continue;
		}
		if (substr(s, 0, 5) != 'slot=')
			continue;

		let slot = -1, mac = '', up_kbps = 0, down_kbps = 0;
		let tx_pkts = 0, tx_bytes = 0, tx_drops = 0;
		let rx_pkts = 0, rx_bytes = 0, rx_drops = 0;
		for (let tok in split(s, /\s+/)) {
			let eq = index(tok, '=');
			if (eq <= 0)
				continue;
			let k = substr(tok, 0, eq);
			let v = substr(tok, eq + 1);
			if (k == 'slot') slot = +v;
			else if (k == 'mac') mac = normalize_mac(v) || lc(v);
			else if (k == 'up_kbps') up_kbps = +v;
			else if (k == 'down_kbps') down_kbps = +v;
			else if (k == 'tx_pkts' || k == 'tx_packets') tx_pkts = +v;
			else if (k == 'tx_bytes') tx_bytes = +v;
			else if (k == 'tx_drops') tx_drops = +v;
			else if (k == 'rx_pkts' || k == 'rx_packets') rx_pkts = +v;
			else if (k == 'rx_bytes') rx_bytes = +v;
			else if (k == 'rx_drops') rx_drops = +v;
		}
		if (slot < 0 || mac == '')
			continue;

		push(out.items, {
			idx: slot,
			mac,
			ingress_kbps: up_kbps,
			egress_kbps: down_kbps,
			ingress_vm: slot,
			egress_vm: slot,
			ingress_pol1: 0,
			egress_pol1: 0,
			ingress_pkts: tx_pkts,
			ingress_bytes: tx_bytes,
			ingress_drops: tx_drops,
			egress_pkts: rx_pkts,
			egress_bytes: rx_bytes,
			egress_drops: rx_drops,
			tx_packets: tx_pkts,
			tx_bytes,
			tx_drops,
			rx_packets: rx_pkts,
			rx_bytes,
			rx_drops,
			last_delta_in: 0,
			last_delta_out: 0
		});
	}

	if (!saw_header && length(out.items) == 0)
		return out;
	out.available = true;
	let max_slots = out.entries_max > 0 ? out.entries_max : HOSTPOL_MAX_ENTRIES;
	out.entries_max = max_slots;
	out.entries_used = length(out.items);
	out.vmeters_used = length(out.items);
	out.vmeters_max = max_slots;
	return out;
};

/**
 * Parse /proc/airoha_dpi/hw_hosts exported by kmod-airoha-dpi (AN7581 QDMA
 * 64-bit HW ACNT_G2 merged with pre-offload CPU counters, up to 63 LAN MACs).
 */
export function parse_dpi_hw_hosts(text) {
	let out = {
		available: false,
		hw_acnt: false,
		max: 63,
		count: 0,
		items: [],
		by_mac: {}
	};
	if (text == null || trim('' + text) == '')
		return out;

	let saw_header = false;
	for (let raw in split('' + text, '\n')) {
		let s = trim(raw);
		if (s == '')
			continue;
		if (substr(s, 0, 7) == 'engine=') {
			saw_header = true;
			for (let tok in split(s, /\s+/)) {
				let eq = index(tok, '=');
				if (eq <= 0)
					continue;
				let k = substr(tok, 0, eq);
				let v = substr(tok, eq + 1);
				if (k == 'hw_acnt')
					out.hw_acnt = (v == '1');
				else if (k == 'max') {
					let mv = +v;
					if (mv > 0)
						out.max = mv;
				}
				else if (k == 'count')
					out.count = +v;
			}
			continue;
		}
		if (substr(s, 0, 5) != 'slot=')
			continue;

		let slot = -1, mac = '';
		let ul_pkts = 0, ul_bytes = 0, dl_pkts = 0, dl_bytes = 0;
		for (let tok in split(s, /\s+/)) {
			let eq = index(tok, '=');
			if (eq <= 0)
				continue;
			let k = substr(tok, 0, eq);
			let v = substr(tok, eq + 1);
			if (k == 'slot') slot = +v;
			else if (k == 'mac') mac = normalize_mac(v) || lc(v);
			else if (k == 'ul_pkts') ul_pkts = +v;
			else if (k == 'ul_bytes') ul_bytes = +v;
			else if (k == 'dl_pkts') dl_pkts = +v;
			else if (k == 'dl_bytes') dl_bytes = +v;
		}
		if (slot < 0 || mac == '')
			continue;

		let rec = {
			slot,
			mac,
			ul_pkts,
			ul_bytes,
			dl_pkts,
			dl_bytes,
			hw_acnt: out.hw_acnt
		};
		push(out.items, rec);
		out.by_mac[mac] = rec;
	}

	if (!saw_header && length(out.items) == 0)
		return out;
	out.available = true;
	out.count = length(out.items);
	for (let it in out.items)
		it.hw_acnt = out.hw_acnt;
	return out;
};

/**
 * Validate MT7530 hardware mirror UCI options in airoha_qos.global.
 */
export function normalize_mirror_config(global_sec) {
	global_sec = global_sec || {};
	let enabled = is_truthy(global_sec.mirror_enabled ?? '0');
	let raw_dir = lc(trim('' + (global_sec.mirror_dir ?? 'both')));
	let dir = (raw_dir == 'ingress' || raw_dir == 'egress' || raw_dir == 'both') ? raw_dir : 'both';
	let raw_port = lc(trim('' + (global_sec.mirror_port ?? '')));
	let monitor_port = match(raw_port, /^lan[1-4]$/) ? raw_port : '';
	let raw_src = global_sec.mirror_src;
	let toks = (type(raw_src) == 'array')
		? raw_src
		: split(trim('' + (raw_src ?? '')), /[[:space:],;]+/);
	let seen = {};
	let sources = [];
	for (let t in toks) {
		let d = lc(trim('' + (t ?? '')));
		if (!match(d, /^lan[1-4]$/) || d == monitor_port || exists(seen, d))
			continue;
		seen[d] = true;
		push(sources, d);
	}
	return {
		enabled: enabled && monitor_port != '' && length(sources) > 0,
		dir,
		monitor_port,
		sources
	};
};

/**
 * Parse `tc filter show dev <dev> ingress` and `egress` for MT7530 hardware
 * `matchall` `mirred` mirror rules.
 */
export function parse_tc_mirror_filters(dev, ingress_out, egress_out) {
	let res = {
		dev,
		ingress: false,
		egress: false,
		target: null,
		in_hw: false,
		filters: []
	};

	let scan_dir = (dir, raw) => {
		if (raw == null || trim('' + raw) == '')
			return;
		let cur = null;
		let flush = () => {
			if (cur != null && cur.target != null) {
				push(res.filters, cur);
				if (dir == 'ingress') res.ingress = true;
				else res.egress = true;
				if (res.target == null) res.target = cur.target;
				if (cur.in_hw) res.in_hw = true;
			}
			cur = null;
		};
		for (let line in split('' + raw, '\n')) {
			let s = trim(line);
			if (s == '')
				continue;
			if (substr(s, 0, 7) == 'filter ') {
				let fm = match(s, /^filter\s+protocol\s+(\S+)\s+pref\s+([0-9]+)\s+(\S+)/);
				let hm = match(s, /\bhandle\s+(\S+)/);
				if (fm != null) {
					let proto = fm[1];
					let pref = +fm[2];
					let kind = fm[3];
					let handle = hm ? hm[1] : null;
					/* iproute2 prints a header line followed by a matching handle line */
					if (cur != null && cur.kind == kind && cur.pref == pref && cur.proto == proto &&
					    cur.handle == null && handle != null) {
						cur.handle = handle;
					} else {
						flush();
						cur = { dir, proto, pref, kind, handle, target: null, in_hw: false };
					}
					if (match(s, /\bin_hw\b/) != null)
						cur.in_hw = true;
				}
				continue;
			}
			if (cur == null)
				continue;
			if (match(s, /\bin_hw\b/) != null)
				cur.in_hw = true;
			let mm = match(s, /mirred\s*\([^)]*Egress Mirror to device\s+(lan[0-9]+)/i);
			if (mm != null)
				cur.target = mm[1];
		}
		flush();
	};

	scan_dir('ingress', ingress_out);
	scan_dir('egress', egress_out);
	return res;
};

/**
 * Inspect MT7530 DSA switch hardware port mirroring across LAN devices using
 * `read_cmd_fn(dev, dir)` returning `tc filter show dev <dev> <dir>` output.
 */
export function parse_mt7530_mirror(lan_devs, read_cmd_fn) {
	let sources = [];
	let monitor_port = '';
	for (let dev in (lan_devs || [])) {
		if (!match('' + dev, /^lan[0-9]+$/))
			continue;
		let ing = read_cmd_fn ? read_cmd_fn(dev, 'ingress') : '';
		let egr = read_cmd_fn ? read_cmd_fn(dev, 'egress') : '';
		let parsed = parse_tc_mirror_filters(dev, ing, egr);
		if (!parsed.ingress && !parsed.egress)
			continue;
		if (monitor_port == '' && parsed.target != null)
			monitor_port = parsed.target;
		push(sources, {
			dev,
			ingress: parsed.ingress,
			egress: parsed.egress,
			target: parsed.target || '',
			in_hw: parsed.in_hw
		});
	}
	return {
		available: true,
		backend: 'mt7530_tc_mirred',
		enabled: length(sources) > 0,
		monitor_port,
		sources
	};
};

const DOS_NFT_DEFS = [
	{ id: 'null_scan', label: 'TCP NULL Scan' },
	{ id: 'xma_scan', label: 'TCP Xmas Scan' },
	{ id: 'syn_fin_scan', label: 'TCP SYN+FIN Scan' },
	{ id: 'blat_attacks', label: 'Blat (SYN+RST)' },
	{ id: 'icmp_fragment', label: 'ICMP Fragment' },
	{ id: 'syn_flood', label: 'SYN Flood' },
	{ id: 'fin_flood', label: 'FIN Flood' },
	{ id: 'icmp_flood', label: 'ICMP / ICMPv6 Flood' }
];

/**
 * Parse live nftables counters from `nft list chain inet fw4 airoha_qos_dos`.
 */
export function parse_dos_nft_status(nft_chain_dump, global_sec) {
	global_sec = global_sec || {};
	let enabled = is_truthy(global_sec.enabled ?? '1') && is_truthy(global_sec.dos_enabled ?? '0');
	let icmp_th = parse_uint(global_sec.dos_icmp_th, 1, 65535) ?? DOS_DEFAULT_ICMP_TH;
	let syn_th = parse_uint(global_sec.dos_syn_th, 1, 65535) ?? DOS_DEFAULT_SYN_TH;
	let fin_th = parse_uint(global_sec.dos_fin_th, 1, 65535) ?? DOS_DEFAULT_FIN_TH;

	let disabled_raw = global_sec.dos_disabled_types;
	let disabled_set = {};
	let disabled_types = [];
	let add_dis = (item) => {
		let k = trim('' + (item ?? ''));
		if (k != '' && !exists(disabled_set, k)) {
			disabled_set[k] = true;
			push(disabled_types, k);
		}
	};
	if (type(disabled_raw) == 'array') {
		for (let item in disabled_raw)
			add_dis(item);
	} else if (type(disabled_raw) == 'string' && trim(disabled_raw) != '') {
		for (let item in split(trim(disabled_raw), /[ ,\t]+/))
			add_dis(item);
	}

	let stats = {};
	let saw_rule = false;
	for (let line in split('' + (nft_chain_dump ?? ''), '\n')) {
		let m = match(line, /counter packets ([0-9]+) bytes ([0-9]+).*comment "airoha-qos:dos:([a-z0-9_]+)"/);
		if (m == null)
			continue;
		saw_rule = true;
		let pkts = +m[1];
		let bytes = +m[2];
		let id = m[3] == 'icmpv6_flood' ? 'icmp_flood' : m[3];
		if (!exists(stats, id))
			stats[id] = { drops: 0, bytes: 0 };
		stats[id].drops += pkts;
		stats[id].bytes += bytes;
	}

	let types = [];
	let total_drops = 0;
	for (let def in DOS_NFT_DEFS) {
		let st = stats[def.id] || { drops: 0, bytes: 0 };
		total_drops += st.drops;
		push(types, {
			id: def.id,
			label: def.label,
			enabled: enabled && !exists(disabled_set, def.id),
			drops: st.drops,
			bytes: st.bytes
		});
	}

	return {
		available: true,
		backend: 'nftables',
		enabled,
		icmp_th,
		syn_th,
		fin_th,
		disabled_types,
		types,
		total_drops,
		nft_dos_enabled: saw_rule || (enabled && nft_chain_dump != null && index('' + nft_chain_dump, 'airoha_qos_dos') >= 0)
	};
};
