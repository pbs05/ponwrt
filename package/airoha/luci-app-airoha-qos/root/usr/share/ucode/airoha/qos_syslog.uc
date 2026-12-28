// SPDX-License-Identifier: GPL-2.0-only
'use strict';

import { open, readfile } from 'fs';
import { parse_audit_line } from 'airoha.audit_event';

export const PACKAGE = 'airoha_audit_syslog';
export const RUN_DIR = getenv('AIROHA_RUN_DIR') || '/var/run/airoha-qos';
export const STATE = RUN_DIR + '/syslog.json';
export const SOURCES = [
	'tls_sni', 'quic_sni', 'http_host', 'audit_sni', 'oaf_bytes', 'bt_dpi',
	'port_sig', 'elephant', 'pps_guard', 'audit_dns', 'manual', 'exempt', 'nft_rule', 'none'
];
export const PRIVACY = [
	'include_mac', 'include_device_name', 'include_src_ip',
	'include_dst_ip', 'include_domain', 'include_category'
];
const SEVERITIES = ['emerg', 'alert', 'crit', 'err', 'warning', 'notice', 'info', 'debug'];
const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
// Only fixed group IDs have a permanent category. Slots 11..24 are dynamic.
const CATEGORIES = {
	'1': 'mobile_game', '2': 'pc_game', '3': 'voice_meeting', '4': 'remote_desk',
	'5': 'education', '6': 'im_chat', '7': 'video_live', '8': 'finance', '9': 'download_bulk',
	'10': 'custom', '25': 'bt_dpi', '26': 'elephant', '27': 'pps_guard',
	'28': 'manual', '29': 'console_game', '30': 'classify_custom', '31': 'other'
};

export function enabled(v) {
	return v === true || v === 1 || v === '1' || v === 'on' || v === 'true' || v === 'yes';
};

// POSIX REG_NEWLINE makes ^ and $ match individual lines, including a prefix.
function whole(value, pattern) {
	let m = match(value, pattern);
	return m && m[0] === value;
}

function unicast(addr) {
	if (!whole(addr, /^[a-fA-F0-9:.]+$/) || length(addr) > 45)
		return false;
	let ip = iptoarr(addr);
	if (!ip) return false;
	if (length(ip) == 4) return ip[0] > 0 && ip[0] < 224;
	// Reject multicast, link-local and mapped IPv4.
	return arrtoip(ip) != '::' && ip[0] != 255 && !(ip[0] == 254 && ip[1] >= 128 && ip[1] < 192)
		&& index(arrtoip(ip), '::ffff:') != 0;
}

// Called on both RPC input and the actual UCI section, including manual edits.
export function validate(raw) {
	raw = raw || {};
	let cfg = {
		enabled: enabled(raw.enabled),
		server: trim('' + (raw.server ?? '')),
		port: +(raw.port ?? 514),
		format: raw.format ?? 'rfc5424_json',
		facility: raw.facility ?? 'local5',
		severity: raw.severity ?? 'info',
		hostname: trim('' + (raw.hostname ?? '')),
		interval_ms: +(raw.interval_ms ?? 1000),
		source: []
	};
	if ((cfg.enabled || cfg.server != '') && !unicast(cfg.server))
		return { error: 'Enter a unicast IPv4 or IPv6 address.' };
	if (!whole('' + (raw.port ?? 514), /^[0-9]{1,5}$/) || cfg.port < 1 || cfg.port > 65535)
		return { error: 'Enter a UDP port from 1 to 65535.' };
	if (cfg.hostname != '' && !whole(cfg.hostname, /^[a-zA-Z0-9][a-zA-Z0-9_.-]{0,62}$/))
		return { error: 'Invalid Syslog hostname.' };
	if (!whole(cfg.facility, /^local[0-7]$/) || index(SEVERITIES, cfg.severity) < 0 ||
	    index(['rfc5424_json', 'rfc3164'], cfg.format) < 0 ||
	    index(['500', '1000', '3000', '5000'], '' + (raw.interval_ms ?? 1000)) < 0)
		return { error: 'Invalid Syslog format, priority or interval.' };
	let selected = raw.source ?? slice(SOURCES, 0, 9);
	if (type(selected) == 'string') selected = [selected];
	if (type(selected) != 'array' || length(selected) > length(SOURCES))
		return { error: 'Invalid event selection.' };
	for (let s in selected) {
		if (index(SOURCES, s) < 0) return { error: 'Invalid event selection.' };
		if (index(cfg.source, s) < 0) push(cfg.source, s);
	}
	if (!length(cfg.source)) return { error: 'Select at least one event type.' };
	for (let key in PRIVACY)
		cfg[key] = enabled(raw[key] ?? (key == 'include_category'));
	return { config: cfg };
};

export function router_name(cfg) {
	let name = cfg.hostname || trim(readfile('/proc/sys/kernel/hostname') || '');
	return whole(name, /^[a-zA-Z0-9][a-zA-Z0-9_.-]{0,62}$/) ? name : 'airoha';
};

function clean(v) {
	return replace('' + v, /[[:cntrl:]]+/g, ' ');
}

function fields(cfg, e, names) {
	if (!e) return { version: 1, event: 'syslog_test' };
	let obj = {
		version: 1, event: 'dpi_audit', seq: e.seq, ts: e.ts, family: e.family,
		proto: e.proto, sport: e.sport, dport: e.dport, source: e.source,
		cos: e.cos, audit_grp: e.audit_grp, bytes_at_event: e.bytes
	};
	if (e.app_id) obj.app_id = clean(e.app_id);
	if (e.app_name) obj.app_name = clean(e.app_name);
	if (cfg.include_category && CATEGORIES[e.audit_grp]) obj.category = CATEGORIES[e.audit_grp];
	if (cfg.include_domain && e.host) obj.host = clean(e.host);
	if (cfg.include_src_ip) obj.src = e.src;
	if (cfg.include_dst_ip) obj.dst = e.dst;
	if (cfg.include_mac && e.mac) obj.mac = e.mac;
	if (cfg.include_device_name && names) {
		let n = names[e.mac] || names[e.src];
		if (n && !iptoarr(n) && !match(n, /^([a-fA-F0-9]{2}:){5}[a-fA-F0-9]{2}$/))
			obj.device = clean(n);
	}
	return obj;
}

function encode(obj, legacy) {
	if (!legacy) return sprintf('%J', obj);
	let kv = [];
	for (let key in keys(obj))
		push(kv, key + '=' + sprintf('%J', obj[key]));
	return join(' ', kv);
}

// One datagram per event. Always re-encode complete fields, never cut JSON or UTF-8.
export function message(cfg, router, e, names) {
	let legacy = cfg.format == 'rfc3164';
	let pri = (16 + int(substr(cfg.facility, 5))) * 8 + index(SEVERITIES, cfg.severity);
	let ts = e ? e.ts : time();
	let t = legacy ? localtime(ts) : gmtime(ts);
	let hdr = legacy
		? sprintf('<%d>%s %2d %02d:%02d:%02d %s airoha-audit: ', pri, MONTHS[t.mon-1],
			t.mday, t.hour, t.min, t.sec, router)
		: sprintf('<%d>1 %04d-%02d-%02dT%02d:%02d:%02dZ %s airoha-audit - %s - ',
			pri, t.year, t.mon, t.mday, t.hour, t.min, t.sec, router, e ? 'DPI' : 'TEST');
	let obj = fields(cfg, e, names);
	let msg = hdr + encode(obj, legacy);
	for (let key in ['device', 'app_name', 'host', 'app_id']) {
		if (length(msg) <= 1024) return msg;
		delete obj[key];
		obj.truncated = true;
		msg = hdr + encode(obj, legacy);
	}
	return length(msg) <= 1024 ? msg : null;
};

// Snapshot is newest first. Collect only raw new rows, close procfs before network I/O.
export function read_delta(path, last) {
	let fd = open(path, 'r');
	if (!fd) return null;
	let rows = [], newest = null, oldest = null, malformed = 0;
	for (let i = 0; i < 4096; i++) {
		let line = fd.read('line');
		if (line == null) {
			if (fd.read(1) !== '') { fd.close(); return null; }
			break;
		}
		if (!length(line)) break;
		let tab = index(line, '\t');
		let seq = tab > 0 ? +substr(line, 0, tab) : 0;
		if (!(seq > 0) || (oldest != null && seq >= oldest)) { malformed++; continue; }
		if (newest == null) {
			newest = seq;
			if (last == null) break;
			if (seq < last) last = 0; // module reloaded
		}
		if (seq <= last) break;
		oldest = seq;
		push(rows, line);
	}
	fd.close();
	return { rows, last: newest ?? last ?? 0, malformed,
		missed: oldest != null && last != null && oldest > last + 1 ? oldest - last - 1 : 0 };
};

export function decode(line) {
	let e = parse_audit_line(trim(line));
	if (!e || !(e.seq > 0) || !(e.ts >= 0 && e.ts <= 253402300799) ||
	    (e.family != 4 && e.family != 6) || !iptoarr(e.src) || !iptoarr(e.dst) ||
	    !(e.sport >= 0 && e.sport <= 65535 && e.dport >= 0 && e.dport <= 65535) ||
	    !(e.proto >= 0 && e.proto <= 255 && type(e.cos) == 'int' && e.cos >= -2 && e.cos <= 7) ||
	    !(e.audit_grp >= 0 && e.audit_grp <= 31 && e.bytes >= 0) ||
	    index(SOURCES, e.source) < 0)
		return null;
	return e;
};
