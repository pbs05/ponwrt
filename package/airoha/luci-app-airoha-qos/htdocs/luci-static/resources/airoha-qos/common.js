// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require baseclass';
'require poll';
'require rpc';
'require ui';

function decl(method, params, reject) {
	var spec = {
		object: 'luci.airoha-qos',
		method: method,
		expect: { '': {} },
		reject: reject !== false
	};
	if (params)
		spec.params = params;
	return rpc.declare(spec);
}

var callStatusRpc = decl('status');
var callStatusScopedRpc = decl('status', ['scope']);
var callConntrackRpc = decl('conntrack_flows', ['limit']);
var callRuleHitsDetailRpc = decl('rule_hits_detail', ['kind', 'id', 'cos']);
var callReclassifyRpc = decl('reclassify_flow', ['family', 'proto', 'src', 'sport', 'dst', 'dport', 'cos']);
var callQuickHostLimitRpc = decl('quick_host_limit', ['mac', 'name', 'ingress_kbps', 'egress_kbps', 'remove']);
var callQuickConsoleBoostRpc = decl('quick_console_boost', ['ip', 'mac', 'name', 'cos', 'remove']);
var callApplyQueuePresetRpc = decl('apply_queue_preset', ['preset', 'strict_bands', 'ports']);
var callResetCountersRpc = decl('reset_counters');
var callOafGetRpc = decl('oaf_get');
var callOafSaveRpc = decl('oaf_save', ['text']);
var callOafResetRpc = decl('oaf_reset');
var callApplyRpc = decl('apply');
var callApplyPresetRpc = decl('apply_preset', ['preset']);
var callClearHostMibRpc = decl('clear_host_mib', ['mac']);
var callClearDosFloodRpc = decl('clear_dos_flood', ['scope']);
var callAppCatalogRpc = decl('app_catalog', ['offset', 'limit'], false);
var callAppCatalogFullRpc = decl('app_catalog_full', ['offset', 'limit']);
var callAppCatalogSaveAppRpc = decl('app_catalog_save_app', ['id', 'orig_id', 'name', 'cat', 'domains', 'tcp', 'udp']);
var callAppCatalogDeleteAppRpc = decl('app_catalog_delete_app', ['id']);
var callAppCatalogImportRpc = decl('app_catalog_import', ['format', 'mode', 'payload', 'default_cat', 'target_app_id', 'target_app_name']);
var callAppCatalogResetRpc = decl('app_catalog_reset');
var callApplyCatalogRulesRpc = decl('apply_catalog_rules', ['mode', 'match_type', 'target_id', 'cos']);
var callAuditStatusRpc = decl('audit_status');
var callAuditEventsRpc = decl('audit_events', ['q', 'device', 'grp', 'source', 'window_sec', 'limit', 'offset', 'ts_from', 'ts_to']);
var callAuditClearRpc = decl('audit_clear', ['scope']);
var callAuditSaveConfigRpc = decl('audit_save_config', ['enabled', 'quic_sni', 'dns_audit', 'storage_mode', 'usb_path', 'retain_days']);
var callAuditSetDeviceNameRpc = decl('audit_set_device_name', ['mac', 'name']);
var callAuditSetGroupRateRpc = decl('audit_set_group_rate', ['grp', 'label', 'ul_kbps', 'dl_kbps']);
var callApplimitStatusRpc = decl('applimit_status');
var callApplimitSaveRpc = decl('applimit_save', ['id', 'enabled', 'name', 'match_type', 'app_ids', 'domains', 'category', 'dynamic_type', 'ul_kbps', 'dl_kbps', 'action', 'proto', 'ports', 'schedule_enabled', 'schedule_days', 'schedule_start', 'schedule_end']);
var callApplimitToggleRpc = decl('applimit_toggle', ['id', 'enabled']);
var callApplimitDeleteRpc = decl('applimit_delete', ['id']);
var callApplimitClearMibRpc = decl('applimit_clear_mib');
var callHostStatusRpc = decl('host_status');
var callHostSaveRpc = decl('host_save', ['id', 'enabled', 'name', 'mac', 'action', 'ingress_kbps', 'egress_kbps', 'schedule_enabled', 'schedule_days', 'schedule_start', 'schedule_end']);
var callHostToggleRpc = decl('host_toggle', ['id', 'enabled']);
var callHostDeleteRpc = decl('host_delete', ['id']);
var callHostClearCountersRpc = decl('host_clear_counters', ['mac']);
var callSetQosEnabledRpc = decl('set_qos_enabled', ['enabled']);
var callSetSiliconTuningRpc = decl('set_silicon_tuning', ['action', 'qdma', 'enabled', 'time_us', 'fast_replace', 'cc']);

var callHostHintsRpc = rpc.declare({
	object: 'luci-rpc',
	method: 'getHostHints',
	expect: { '': {} },
	reject: false
});

var CATALOG_CACHE_KEY = 'ah_qos_app_catalog_v1';
var CSS_VER = '20261222b';
var _catalogMemCache = null;

function invalidateAppCatalogCache() {
	_catalogMemCache = null;
	try {
		if (typeof window !== 'undefined' && window.sessionStorage)
			window.sessionStorage.removeItem(CATALOG_CACHE_KEY);
	} catch (e) {}
}

function wrapCatalogMutator(fn) {
	return function() {
		return fn.apply(null, arguments).then(function(res) {
			invalidateAppCatalogCache();
			return res;
		});
	};
}

var callAppCatalogSaveAppCached = wrapCatalogMutator(callAppCatalogSaveAppRpc);
var callAppCatalogDeleteAppCached = wrapCatalogMutator(callAppCatalogDeleteAppRpc);
var callAppCatalogImportCached = wrapCatalogMutator(callAppCatalogImportRpc);
var callAppCatalogResetCached = wrapCatalogMutator(callAppCatalogResetRpc);

function fetchAppCatalog() {
	var pageSize = 2000;
	var acc = {
		version: '',
		source: '',
		custom: false,
		domain_total: 0,
		port_total: 0,
		categories: [],
		apps: []
	};

	function buildFp(res) {
		return [
			res.version || '',
			Number(res.total_apps || (res.apps ? res.apps.length : 0)),
			Number(res.domain_total || 0),
			Number(res.port_total || 0),
			res.custom ? 1 : 0
		].join('|');
	}

	function readCached(fp, expectedTotal) {
		if (_catalogMemCache && _catalogMemCache.fp === fp &&
		    _catalogMemCache.data && Array.isArray(_catalogMemCache.data.apps) &&
		    _catalogMemCache.data.apps.length === expectedTotal) {
			return _catalogMemCache.data;
		}
		try {
			if (typeof window !== 'undefined' && window.sessionStorage) {
				var raw = window.sessionStorage.getItem(CATALOG_CACHE_KEY);
				if (raw) {
					var parsed = JSON.parse(raw);
					if (parsed && parsed.fp === fp && parsed.data &&
					    Array.isArray(parsed.data.apps) &&
					    parsed.data.apps.length === expectedTotal) {
						_catalogMemCache = { fp: fp, data: parsed.data };
						return parsed.data;
					}
				}
			}
		} catch (e) {}
		return null;
	}

	function writeCached(fp, data) {
		_catalogMemCache = { fp: fp, data: data };
		try {
			if (typeof window !== 'undefined' && window.sessionStorage)
				window.sessionStorage.setItem(CATALOG_CACHE_KEY, JSON.stringify({ fp: fp, data: data }));
		} catch (e) {}
	}

	function finishSequential(offset, fp) {
		return callAppCatalogRpc(offset, pageSize).then(function(res) {
			if (!res || !Array.isArray(res.apps))
				return acc;
			for (var i = 0; i < res.apps.length; i++)
				acc.apps.push(res.apps[i]);
			if (res.has_more && res.apps.length > 0)
				return finishSequential(res.next_offset || (offset + res.apps.length), fp);
			writeCached(fp, acc);
			return acc;
		});
	}

	return callAppCatalogRpc(0, pageSize).then(function(res) {
		if (!res || !Array.isArray(res.apps))
			return acc;
		var totalApps = Number(res.total_apps || res.apps.length);
		var fp = buildFp(res);
		var hit = readCached(fp, totalApps);
		if (hit)
			return hit;

		acc.version = res.version || '';
		acc.source = res.source || '';
		acc.custom = !!res.custom;
		acc.domain_total = res.domain_total || 0;
		acc.port_total = res.port_total || 0;
		acc.categories = res.categories || [];
		for (var i = 0; i < res.apps.length; i++)
			acc.apps.push(res.apps[i]);

		if (!res.has_more || res.apps.length === 0) {
			writeCached(fp, acc);
			return acc;
		}

		var nextOff = res.next_offset || res.apps.length;
		if (totalApps > nextOff) {
			var offsets = [];
			for (var off = nextOff; off < totalApps; off += pageSize)
				offsets.push(off);
			return Promise.all(offsets.map(function(o) {
				return callAppCatalogRpc(o, pageSize);
			})).then(function(chunks) {
				for (var c = 0; c < chunks.length; c++) {
					var list = chunks[c] && Array.isArray(chunks[c].apps) ? chunks[c].apps : [];
					for (var j = 0; j < list.length; j++)
						acc.apps.push(list[j]);
				}
				writeCached(fp, acc);
				return acc;
			});
		}

		return finishSequential(nextOff, fp);
	});
}

function ensureCss() {
	var id = 'airoha-qos-css';
	var wantHref = L.resource('airoha-qos/common.css') + '?v=' + CSS_VER;
	var existing = document.getElementById(id);
	if (existing) {
		if (existing.getAttribute('href') !== wantHref)
			existing.setAttribute('href', wantHref);
		return;
	}
	document.head.appendChild(E('link', {
		id: id,
		rel: 'stylesheet',
		href: wantHref
	}));
}

var ICON_PATHS = {
	clock: ['<circle cx="12" cy="12" r="9"/>', '<path d="M12 7v5l3 2"/>'],
	pause: ['<rect x="6" y="5" width="4" height="14" rx="1"/>', '<rect x="14" y="5" width="4" height="14" rx="1"/>'],
	bolt: ['<path d="M13 2 4 14h7l-1 8 9-12h-7z"/>'],
	ban: ['<circle cx="12" cy="12" r="9"/>', '<path d="M5.6 5.6 18.4 18.4"/>'],
	film: ['<rect x="3" y="5" width="18" height="14" rx="2"/>', '<path d="M7 5v14M17 5v14M3 10h4M17 10h4M3 14h4M17 14h4"/>'],
	phone: ['<rect x="7" y="2" width="10" height="20" rx="2"/>', '<path d="M11 18h2"/>'],
	cloud: ['<path d="M17.5 19H7a4.5 4.5 0 0 1-.8-8.9A6 6 0 0 1 17.8 9a4 4 0 0 1-.3 10z"/>'],
	magnet: ['<path d="M6 4v7a6 6 0 0 0 12 0V4"/><path d="M6 8h4M14 8h4"/>'],
	radio: ['<circle cx="12" cy="12" r="2"/>', '<path d="M16.2 7.8a6 6 0 0 1 0 8.4M7.8 16.2a6 6 0 0 1 0-8.4M19.1 4.9a10 10 0 0 1 0 14.2M4.9 19.1a10 10 0 0 1 0-14.2"/>'],
	plug: ['<path d="M12 22v-5M9 8V2M15 8V2M18 8v5a4 4 0 0 1-4 4h-4a4 4 0 0 1-4-4V8z"/>'],
	globe: ['<circle cx="12" cy="12" r="9"/>', '<path d="M3 12h18M12 3a14 14 0 0 1 0 18M12 3a14 14 0 0 0 0 18"/>'],
	moon: ['<path d="M21 12.8A9 9 0 1 1 11.2 3a7 7 0 0 0 9.8 9.8z"/>'],
	laptop: ['<rect x="3" y="4" width="18" height="12" rx="2"/>', '<path d="M2 20h20"/>'],
	chart: ['<path d="M3 3v18h18"/>', '<path d="M7 15v3M12 10v8M17 6v12"/>'],
	edit: ['<path d="M12 20h9"/>', '<path d="M16.5 3.5a2.1 2.1 0 0 1 3 3L7 19l-4 1 1-4z"/>'],
	star: ['<polygon points="12 2 15.1 8.3 22 9.3 17 14.1 18.2 21 12 17.8 5.8 21 7 14.1 2 9.3 8.9 8.3 12 2"/>'],
	reset: ['<path d="M3 12a9 9 0 1 0 3-6.7L3 8"/>', '<path d="M3 3v5h5"/>'],
	shield: ['<path d="M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z"/>']
};

function icon(name, size) {
	var px = size || 14;
	var svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
	svg.setAttribute('class', 'aq-ico');
	svg.setAttribute('viewBox', '0 0 24 24');
	svg.setAttribute('width', String(px));
	svg.setAttribute('height', String(px));
	svg.setAttribute('aria-hidden', 'true');
	svg.innerHTML = (ICON_PATHS[name] || ICON_PATHS.shield).join('');
	return svg;
}

function badge(text, tone) {
	return E('span', { class: 'aq-badge ' + (tone ? 'aq-' + tone : '') }, [text]);
}

function queueTag(cos) {
	var c = Number(cos);
	if (c === -2) {
		return E('span', {
			class: 'aq-q-tag q-block',
			title: _('Blocked by App / Domain Blacklist (dropped by kernel DPI)')
		}, [_('Blocked')]);
	}
	if (!isFinite(c) || c < 0 || c > 7) {
		return E('span', {
			class: 'aq-q-tag q-audit',
			title: _('Audit only (tracked by kmod-airoha-dpi group stats & logs without overriding VoQ priority)')
		}, [_('Audit')]);
	}
	return E('span', { class: 'aq-q-tag q' + c }, ['Q' + c]);
}

function sourceLabel(src) {
	var map = {
		tls_sni: _('TLS SNI'),
		quic_sni: _('QUIC SNI'),
		http_host: _('HTTP Host'),
		audit_sni: _('Audit SNI'),
		audit_dns: _('DNS Query'),
		oaf_bytes: _('OAF Bytes'),
		oaf_overlap: _('OAF Priority'),
		oaf: _('OAF'),
		bt_dpi: _('Anti-BT DPI'),
		port_sig: _('Port Sig'),
		port_rule: _('Port Rule'),
		dns_set: _('DNS Set'),
		sni_dom: _('SNI Domain'),
		elephant: _('Elephant'),
		pps_guard: _('PPS Guard'),
		manual: _('Manual Pin'),
		exempt: _('Exempt'),
		nft_rule: _('Rule'),
		none: _('Default')
	};
	return map[src] || src || _('Default');
}

function card(title, badgeNode, body, extraClass) {
	return E('section', { class: 'aq-card' + (extraClass ? ' ' + extraClass : '') }, [
		E('div', { class: 'aq-card-head' }, [
			E('h3', {}, [title]),
			badgeNode || E('span')
		]),
		E('div', { class: 'aq-card-body' }, body)
	]);
}

function meterBar(used, total, noAlert) {
	var u = Number(used || 0);
	var t = Math.max(1, Number(total || 1));
	var pct = Math.min(100, Math.round((u / t) * 100));
	var cls = 'aq-meter' + (noAlert ? '' : (pct >= 90 ? ' is-danger' : pct >= 70 ? ' is-warn' : ''));
	return E('div', { class: cls, title: u + ' / ' + t }, [
		E('span', { style: 'width:' + pct + '%' })
	]);
}

function activeFlowSummary(count, total, note) {
	var c = Number(count || 0);
	var t = Number(total || 0);
	var pct = t > 0 ? Math.min(100, Math.round((c / t) * 100)) : 0;
	return [
		E('div', { class: 'aq-kpi' }, [
			_('%d active flows (%d%%)').format(c, pct)
		]),
		meterBar(c, Math.max(1, t), true),
		E('p', { class: 'aq-note' }, [note])
	];
}

function formatBytes(v) {
	if (v == null || !isFinite(Number(v)))
		return '—';
	var n = Number(v);
	var units = ['B', 'KiB', 'MiB', 'GiB', 'TiB'];
	var i = 0;
	while (n >= 1024 && i < units.length - 1) { n /= 1024; i++; }
	return n.toFixed(i ? 2 : 0) + ' ' + units[i];
}

function formatBps(bps) {
	if (bps == null || !isFinite(Number(bps)) || bps < 0)
		return '—';
	var n = Number(bps);
	if (n === 0)
		return '0 bps';
	var units = ['bps', 'Kbps', 'Mbps', 'Gbps'];
	var i = 0;
	while (n >= 1000 && i < units.length - 1) { n /= 1000; i++; }
	return n.toFixed(i ? 2 : 0) + ' ' + units[i];
}

function formatKbpsLimit(kbps) {
	var n = Number(kbps || 0);
	if (!isFinite(n) || n <= 0)
		return _('Unlimited (stats only)');
	if (n >= 1000000)
		return (n / 1000000).toFixed(2).replace(/\.00$/, '') + ' Gbps (' + n + ' kbps)';
	if (n >= 1000)
		return (n / 1000).toFixed(1).replace(/\.0$/, '') + ' Mbps (' + n + ' kbps)';
	return n + ' kbps';
}

function guideCard(title, tips) {
	return card(title || _('User Guide'), badge(_('Guide'), 'muted'), [
		E('ul', { class: 'aq-note', style: 'margin:0;padding-left:18px;line-height:1.8' },
			(tips || []).map(function(t) { return E('li', {}, [t]); }))
	]);
}

function validUnicastMac(val) {
	if (val == null || val === '')
		return _('Please enter a MAC address');
	var s = String(val).trim().toLowerCase();
	if (!/^([0-9a-f]{2}:){5}[0-9a-f]{2}$/.test(s))
		return _('MAC address must be in xx:xx:xx:xx:xx:xx format');
	if (s === '00:00:00:00:00:00' || s === 'ff:ff:ff:ff:ff:ff')
		return _('All-zero or broadcast MAC address is not allowed');
	if (parseInt(s.slice(0, 2), 16) & 1)
		return _('Multicast MAC address is not allowed');
	return true;
}

function parseScheduleDaysClient(raw) {
	var seen = {};
	var out = [];
	String(raw || '').split(/[\s,;]+/).forEach(function(tok) {
		var n = parseInt(tok, 10);
		if (n === 0) n = 7;
		if (n >= 1 && n <= 7 && !seen[n]) {
			seen[n] = true;
			out.push(n);
		}
	});
	out.sort(function(a, b) { return a - b; });
	return out;
}

function formatScheduleDays(raw) {
	var days = parseScheduleDaysClient(raw);
	if (!days.length)
		return '—';
	var key = days.join(',');
	if (key === '1,2,3,4,5,6,7')
		return _('Every day');
	if (key === '1,2,3,4,5')
		return _('Weekdays');
	if (key === '6,7')
		return _('Weekends');
	var names = {
		1: _('Mon'), 2: _('Tue'), 3: _('Wed'), 4: _('Thu'),
		5: _('Fri'), 6: _('Sat'), 7: _('Sun')
	};
	return days.map(function(d) { return names[d] || String(d); }).join('/');
}

function scheduleBadge(rule) {
	if (!rule || !rule.schedule_enabled)
		return null;
	var st = rule.schedule_start || '22:00';
	var en = rule.schedule_end || '07:00';
	var timeLbl = (st === en) ? _('All day') : (st + '–' + en);
	var dayLbl = formatScheduleDays(rule.schedule_days || '1,2,3,4,5,6,7');
	var summary = timeLbl + ' · ' + dayLbl;
	if (!rule.enabled)
		return E('span', { class: 'aq-sched-tag' }, [icon('clock', 12), summary]);
	if (rule.schedule_active)
		return E('span', { class: 'aq-sched-tag is-active' }, [icon('clock', 12), _('Active') + ' · ' + summary]);
	return E('span', { class: 'aq-sched-tag is-waiting' }, [icon('pause', 12), _('Waiting') + ' · ' + summary]);
}

function validateScheduleDraft(draft) {
	if (!draft || !draft.schedule_enabled)
		return true;
	var days = parseScheduleDaysClient(draft.schedule_days);
	if (!days.length)
		return _('Please select at least one day of the week for the schedule');
	var re = /^([01][0-9]|2[0-3]):[0-5][0-9]$/;
	if (!re.test(String(draft.schedule_start || '').trim()) || !re.test(String(draft.schedule_end || '').trim()))
		return _('Schedule start and end times must be in HH:MM format (00:00-23:59)');
	return true;
}

function renderScheduleEditor(draft, onChange) {
	var enabled = !!draft.schedule_enabled;
	var days = parseScheduleDaysClient(draft.schedule_days || '1,2,3,4,5,6,7');
	var daySet = {};
	days.forEach(function(d) { daySet[d] = true; });
	var dayKey = days.join(',');
	var startVal = draft.schedule_start || '22:00';
	var endVal = draft.schedule_end || '07:00';

	function setDays(arr) {
		var clean = parseScheduleDaysClient(arr.join(','));
		draft.schedule_days = clean.join(',');
		if (typeof onChange === 'function') onChange();
	}

	var toggleCb = E('input', {
		type: 'checkbox',
		checked: enabled ? 'checked' : null,
		change: function(ev) {
			draft.schedule_enabled = !!ev.target.checked;
			if (draft.schedule_enabled && !parseScheduleDaysClient(draft.schedule_days).length)
				draft.schedule_days = '1,2,3,4,5,6,7';
			if (typeof onChange === 'function') onChange();
		}
	});

	var children = [
		E('label', { class: 'aq-sched-toggle' }, [
			toggleCb,
			E('span', { style: 'display:inline-flex;align-items:center;gap:6px' }, [icon('clock', 14), _('Enable Scheduled Time Window')]),
			E('span', { class: 'aq-sched-sub' }, [enabled ? '' : _('Off = always active 24/7')])
		])
	];

	if (enabled) {
		var dayPresets = [
			{ lbl: _('Every day'), val: '1,2,3,4,5,6,7' },
			{ lbl: _('Weekdays'), val: '1,2,3,4,5' },
			{ lbl: _('Weekends'), val: '6,7' }
		].map(function(p) {
			return E('button', {
				type: 'button',
				class: 'aq-applim-pill' + (dayKey === p.val ? ' is-active' : ''),
				click: function() { draft.schedule_days = p.val; if (typeof onChange === 'function') onChange(); }
			}, [p.lbl]);
		});

		var dayLabels = [
			[1, _('Mon')], [2, _('Tue')], [3, _('Wed')], [4, _('Thu')],
			[5, _('Fri')], [6, _('Sat')], [7, _('Sun')]
		];
		var dayBtns = dayLabels.map(function(pair) {
			var d = pair[0];
			var active = !!daySet[d];
			return E('button', {
				type: 'button',
				class: 'aq-sched-day-btn' + (active ? ' is-active' : ''),
				click: function() {
					var next = days.slice();
					if (active) next = next.filter(function(x) { return x !== d; });
					else next.push(d);
					setDays(next);
				}
			}, [pair[1]]);
		});

		var startInp = E('input', {
			type: 'time',
			value: startVal,
			change: function(ev) { draft.schedule_start = ev.target.value; if (typeof onChange === 'function') onChange(); },
			input: function(ev) { draft.schedule_start = ev.target.value; }
		});
		var endInp = E('input', {
			type: 'time',
			value: endVal,
			change: function(ev) { draft.schedule_end = ev.target.value; if (typeof onChange === 'function') onChange(); },
			input: function(ev) { draft.schedule_end = ev.target.value; }
		});

		var timePresets = [
			{ lbl: _('Night 22:00–07:00'), s: '22:00', e: '07:00' },
			{ lbl: _('Evening 19:00–23:00'), s: '19:00', e: '23:00' },
			{ lbl: _('Daytime 08:00–18:00'), s: '08:00', e: '18:00' }
		].map(function(tp) {
			var active = (startVal === tp.s && endVal === tp.e);
			return E('button', {
				type: 'button',
				class: 'aq-applim-pill' + (active ? ' is-active' : ''),
				click: function() {
					draft.schedule_start = tp.s;
					draft.schedule_end = tp.e;
					if (typeof onChange === 'function') onChange();
				}
			}, [tp.lbl]);
		});

		var hintText = (startVal > endVal)
			? _('Overnight window: active from %s on selected days until %s the next morning. Outside this window the rule pauses automatically.').format(startVal, endVal)
			: (startVal === endVal
				? _('Full-day window: active 24 hours on selected days only.')
				: _('Daily window: active from %s to %s on selected days. Outside this window the rule pauses automatically.').format(startVal, endVal));

		children.push(
			E('div', { class: 'aq-applim-pills' }, dayPresets),
			E('div', { class: 'aq-sched-days-row' }, dayBtns),
			E('div', { class: 'aq-sched-time-row' }, [
				startInp,
				E('span', { class: 'aq-sched-sub', style: 'text-align:center' }, ['→']),
				endInp
			]),
			E('div', { class: 'aq-applim-pills' }, timePresets),
			E('div', { class: 'aq-applim-hint' }, [hintText])
		);
	}

	return E('div', { class: 'aq-sched-box' }, children);
}

function normalizeHints(raw) {
	var out = {};
	var byIp = {};
	raw = raw || {};
	Object.keys(raw).forEach(function(mac) {
		var item = raw[mac] || {};
		var norm = String(mac).toLowerCase();
		var ips = L.toArray(item.ipaddrs || item.ipv4).concat(L.toArray(item.ip6addrs || item.ipv6));
		var rec = {
			mac: norm,
			name: item.name || '',
			ips: ips,
			label: norm + (item.name ? (' (' + item.name + (ips.length ? ' · ' + ips[0] : '') + ')') :
				(ips.length ? (' (' + ips[0] + ')') : ''))
		};
		out[norm] = rec;
		ips.forEach(function(ip) { byIp[String(ip).toLowerCase()] = rec; });
	});
	Object.defineProperty(out, '_byIp', { value: byIp, enumerable: false });
	return out;
}

function setupLivePage(title, subtitle, liveMount, onData, formNode, opts) {
	ensureCss();
	opts = opts || {};
	var interval = opts.interval || 3;
	var fetcher = opts.fetcher || (opts.statusScope
		? function() { return callStatusScopedRpc(opts.statusScope); }
		: callStatusRpc);
	var cacheKey = opts.cacheKey || (opts.statusScope ? ('ah_qos_s_v1_' + opts.statusScope) : null);
	var updatedEl = E('span', { class: 'aq-updated' }, [_('Loading…')]);
	var paused = false;
	var inFlight = false;
	var prevState = null;

	function readSnapshot() {
		if (!cacheKey)
			return null;
		try {
			if (typeof window !== 'undefined' && window.sessionStorage) {
				var raw = window.sessionStorage.getItem(cacheKey);
				if (raw) {
					var parsed = JSON.parse(raw);
					if (parsed && parsed.data != null && (Date.now() - Number(parsed.ts || 0)) < 300000)
						return parsed.data;
				}
			}
		} catch (e) {}
		return null;
	}

	function writeSnapshot(data) {
		if (!cacheKey || data == null)
			return;
		try {
			if (typeof window !== 'undefined' && window.sessionStorage)
				window.sessionStorage.setItem(cacheKey, JSON.stringify({ ts: Date.now(), data: data }));
		} catch (e) {}
	}

	function refresh(force) {
		if (inFlight)
			return Promise.resolve();
		if (!force && (paused || (typeof document !== 'undefined' && document.hidden)))
			return Promise.resolve();
		inFlight = true;
		return fetcher().then(function(next) {
			inFlight = false;
			var t = new Date();
			updatedEl.textContent = _('Updated at %s').format(t.toTimeString().slice(0, 8));
			onData(next, prevState);
			prevState = next;
			writeSnapshot(next);
		}).catch(function(err) {
			inFlight = false;
			updatedEl.textContent = _('Read failed: %s').format(err && err.message ? err.message : err);
		});
	}

	function manualRefresh() {
		return refresh(true);
	}

	if (typeof document !== 'undefined' && document.addEventListener) {
		var onVisChange = function() {
			if (!liveMount.isConnected) {
				document.removeEventListener('visibilitychange', onVisChange);
				return;
			}
			if (!document.hidden && !paused)
				refresh(true);
		};
		document.addEventListener('visibilitychange', onVisChange);
	}

	var toggleBtn = E('button', {
		type: 'button',
		class: 'btn cbi-button',
		click: function() {
			paused = !paused;
			toggleBtn.textContent = paused ? _('Resume refresh') : _('Pause refresh');
			if (paused) poll.stop();
			else { poll.start(); refresh(true); }
		}
	}, [_('Pause refresh')]);

	var applyBtn = opts.hideApply ? null : E('button', {
		type: 'button',
		class: 'btn cbi-button cbi-button-apply',
		click: function() {
			applyBtn.disabled = true;
			callApplyRpc().then(function(res) {
				applyBtn.disabled = false;
				if (!res || !res.ok)
					ui.addNotification(null, E('p', {}, [_('Applying QoS rules returned error code: %s').format(String(res ? res.code : 'unknown'))]), 'warning');
				return refresh(true);
			}).catch(function(err) {
				applyBtn.disabled = false;
				ui.addNotification(null, E('p', {}, [_('Apply failed: %s').format(err.message || String(err))]), 'error');
			});
		}
	}, [_('Apply Rules Now')]);

	var extraBtns = (opts.extraControls || []).map(function(fn) { return fn(manualRefresh); });

	if (!opts.skipInitialFetch) {
		var snap = readSnapshot();
		if (snap != null) {
			try {
				onData(snap, null);
				prevState = snap;
				updatedEl.textContent = _('Cached · refreshing…');
			} catch (e) {}
		}
	}

	poll.add(function() { return refresh(false); }, interval);
	if (opts.skipInitialFetch) {
		var t0 = new Date();
		updatedEl.textContent = _('Updated at %s').format(t0.toTimeString().slice(0, 8));
	} else {
		refresh(true);
	}

	return E('div', { class: 'ahqos' }, [
		E('div', { class: 'aq-header' }, [
			E('div', {}, [
				E('p', { class: 'aq-eyebrow' }, [opts.eyebrow || _('Airoha AN7581 Smart QoS · First-Packet L7 DPI + PPE2 / QDMA Offload')]),
				E('h2', {}, [title]),
				E('p', { class: 'aq-note' }, [subtitle])
			]),
			E('div', { class: 'aq-controls' }, [updatedEl, toggleBtn].concat(extraBtns).concat([applyBtn && L.hasViewPermission() ? applyBtn : null]))
		]),
		liveMount,
		formNode ? E('div', { class: 'aq-form' }, [formNode]) : null
	]);
}

return baseclass.extend({
	CSS_VER: CSS_VER,
	callStatus: callStatusRpc,
	callStatusScoped: callStatusScopedRpc,
	callConntrack: callConntrackRpc,
	callRuleHitsDetail: callRuleHitsDetailRpc,
	callReclassify: callReclassifyRpc,
	callQuickHostLimit: callQuickHostLimitRpc,
	callQuickConsoleBoost: callQuickConsoleBoostRpc,
	callApplyQueuePreset: callApplyQueuePresetRpc,
	callResetCounters: callResetCountersRpc,
	callOafGet: callOafGetRpc,
	callOafSave: callOafSaveRpc,
	callOafReset: callOafResetRpc,
	callApply: callApplyRpc,
	callApplyPreset: callApplyPresetRpc,
	callClearHostMib: callClearHostMibRpc,
	callClearDosFlood: callClearDosFloodRpc,
	callAppCatalog: callAppCatalogRpc,
	fetchAppCatalog: fetchAppCatalog,
	invalidateAppCatalogCache: invalidateAppCatalogCache,
	callAppCatalogFull: callAppCatalogFullRpc,
	callAppCatalogSaveApp: callAppCatalogSaveAppCached,
	callAppCatalogDeleteApp: callAppCatalogDeleteAppCached,
	callAppCatalogImport: callAppCatalogImportCached,
	callAppCatalogReset: callAppCatalogResetCached,
	callApplyCatalogRules: callApplyCatalogRulesRpc,
	callAuditStatus: callAuditStatusRpc,
	callAuditEvents: callAuditEventsRpc,
	callAuditClear: callAuditClearRpc,
	callAuditSaveConfig: callAuditSaveConfigRpc,
	callAuditSetDeviceName: callAuditSetDeviceNameRpc,
	callAuditSetGroupRate: callAuditSetGroupRateRpc,
	callApplimitStatus: callApplimitStatusRpc,
	callApplimitSave: callApplimitSaveRpc,
	callApplimitToggle: callApplimitToggleRpc,
	callApplimitDelete: callApplimitDeleteRpc,
	callApplimitClearMib: callApplimitClearMibRpc,
	callHostStatus: callHostStatusRpc,
	callHostSave: callHostSaveRpc,
	callHostToggle: callHostToggleRpc,
	callHostDelete: callHostDeleteRpc,
	callHostClearCounters: callHostClearCountersRpc,
	callSetQosEnabled: callSetQosEnabledRpc,
	callSetSiliconTuning: callSetSiliconTuningRpc,
	callHostHints: callHostHintsRpc,
	ensureCss: ensureCss,
	icon: icon,
	badge: badge,
	queueTag: queueTag,
	sourceLabel: sourceLabel,
	card: card,
	guideCard: guideCard,
	meterBar: meterBar,
	activeFlowSummary: activeFlowSummary,
	formatBytes: formatBytes,
	formatBps: formatBps,
	formatKbpsLimit: formatKbpsLimit,
	validUnicastMac: validUnicastMac,
	formatScheduleDays: formatScheduleDays,
	scheduleBadge: scheduleBadge,
	validateScheduleDraft: validateScheduleDraft,
	renderScheduleEditor: renderScheduleEditor,
	normalizeHints: normalizeHints,
	setupLivePage: setupLivePage
});
