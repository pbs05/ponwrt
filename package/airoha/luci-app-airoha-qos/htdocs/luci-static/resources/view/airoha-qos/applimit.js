// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require dom';
'require rpc';
'require ui';
'require view';
'require airoha-qos.common as qos';

/* Resilient RPC fallbacks so a stale browser-cached common.js after sysupgrade never breaks the page. */
function alDecl(method, params) {
	var spec = { object: 'luci.airoha-qos', method: method, expect: { '': {} }, reject: true };
	if (params) spec.params = params;
	return rpc.declare(spec);
}
var callApplimitStatus = (qos && typeof qos.callApplimitStatus === 'function')
	? qos.callApplimitStatus : alDecl('applimit_status');
/* Always declare with full params including action/proto/ports/schedule so a stale cached common.js never strips them. */
var callApplimitSave = alDecl('applimit_save', ['id', 'enabled', 'name', 'match_type', 'app_ids', 'domains', 'category', 'dynamic_type', 'ul_kbps', 'dl_kbps', 'action', 'proto', 'ports', 'schedule_enabled', 'schedule_days', 'schedule_start', 'schedule_end']);
var callApplimitToggle = (qos && typeof qos.callApplimitToggle === 'function')
	? qos.callApplimitToggle : alDecl('applimit_toggle', ['id', 'enabled']);
var callApplimitDelete = (qos && typeof qos.callApplimitDelete === 'function')
	? qos.callApplimitDelete : alDecl('applimit_delete', ['id']);
var callApplimitClearMib = (qos && typeof qos.callApplimitClearMib === 'function')
	? qos.callApplimitClearMib : alDecl('applimit_clear_mib');

var QUICK_PRESETS = [
	{
		key: 'aiyouteng',
		icon: 'film',
		btnLabel: 'iQiyi / Youku / Tencent Video UL 2M',
		name: '爱优腾上行限速',
		match_type: 'apps',
		app_ids: ['04079', '04062', '04057'],
		domains: '71.am\niq.com\nqiyi.com\ncibntv.net\nv.smtcdns.com',
		ul_kbps: 2000,
		dl_kbps: 0
	},
	{
		key: 'shortvideo',
		icon: 'phone',
		btnLabel: 'Short Video (Douyin / Kuaishou / Bilibili)',
		name: '短视频应用限速',
		match_type: 'apps',
		app_ids: ['04001', '04087', '04056'],
		domains: 'douyinvod.com\nbytevcloudcdn.com\nbilivideo.com\nhdslb.com',
		ul_kbps: 2000,
		dl_kbps: 20000
	},
	{
		key: 'cloudbulk',
		icon: 'cloud',
		btnLabel: 'Cloud Drive & Xunlei Bulk Limit',
		name: '网盘与迅雷限速',
		match_type: 'apps',
		app_ids: ['22001', '21001'],
		domains: 'sandai.net\npcsdata.baidu.com',
		ul_kbps: 5000,
		dl_kbps: 50000
	},
	{
		key: 'btdpi',
		icon: 'magnet',
		btnLabel: 'BitTorrent / P2P Limit',
		name: 'BT / P2P 硬件限速',
		action: 'limit',
		match_type: 'dynamic',
		dynamic_type: 'bt_dpi',
		ul_kbps: 2000,
		dl_kbps: 20000
	},
	{
		key: 'global_udp',
		icon: 'radio',
		btnLabel: 'Global UDP Upload Cap',
		name: '全局 UDP 上行限速',
		action: 'limit',
		match_type: 'proto_port',
		proto: 'udp',
		ports: '',
		ul_kbps: 30000,
		dl_kbps: 0
	},
	{
		key: 'custom_ports',
		icon: 'plug',
		btnLabel: 'Custom Port Range Limit',
		name: '',
		action: 'limit',
		match_type: 'proto_port',
		proto: 'tcp_udp',
		ports: '',
		ul_kbps: 10000,
		dl_kbps: 0
	},
	{
		key: 'block_apps',
		icon: 'ban',
		btnLabel: 'Block Apps (Blacklist)',
		name: '',
		action: 'block',
		match_type: 'apps',
		app_ids: [],
		domains: '',
		ul_kbps: 0,
		dl_kbps: 0
	},
	{
		key: 'block_bt',
		icon: 'shield',
		btnLabel: 'Block BitTorrent / P2P',
		name: '拉黑 BT / P2P 流量',
		action: 'block',
		match_type: 'dynamic',
		dynamic_type: 'bt_dpi',
		ul_kbps: 0,
		dl_kbps: 0
	},
	{
		key: 'single_domain',
		icon: 'globe',
		btnLabel: 'Custom Domain Limit',
		name: '',
		action: 'limit',
		match_type: 'domain',
		domains: '',
		ul_kbps: 2000,
		dl_kbps: 0
	}
];

function fmtKbpsCompact(kbps) {
	var n = Number(kbps || 0);
	if (!isFinite(n) || n <= 0) return '';
	if (n >= 1000000) return (n / 1000000).toFixed(2).replace(/\.?0+$/, '') + ' Gbps';
	if (n >= 1000) return (n / 1000).toFixed(2).replace(/\.?0+$/, '') + ' Mbps';
	return Math.round(n) + ' kbps';
}

function parseDomainsClient(raw) {
	var out = [];
	var seen = {};
	String(raw || '').split(/[\r\n,;\s]+/).forEach(function(tok) {
		var s = tok.trim();
		if (!s || s.charAt(0) === '#') return;
		s = s.replace(/^(DOMAIN-SUFFIX|DOMAIN-KEYWORD|DOMAIN|HOST-SUFFIX|HOST),/i, '');
		s = s.replace(/^https?:\/\//i, '');
		var slash = s.indexOf('/');
		if (slash >= 0) s = s.slice(0, slash);
		var colon = s.indexOf(':');
		if (colon >= 0) s = s.slice(0, colon);
		s = s.replace(/^(\*\.|\+\.|\.)+/, '').toLowerCase();
		if (s.length >= 3 && s.indexOf('.') > 0 && /^[a-z0-9._-]+$/.test(s) && !seen[s]) {
			seen[s] = true;
			out.push(s);
		}
	});
	return out;
}

function parseCustomPortsClient(raw) {
	var specs = [];
	var seen = {};
	var invalid = '';
	var tokens = String(raw || '').trim().split(/[\r\n,;\s]+/).filter(Boolean);
	for (var i = 0; i < tokens.length; i++) {
		var s = tokens[i];
		var pmin = 0, pmax = 0;
		var rm = /^([0-9]+)[-:]([0-9]+)$/.exec(s);
		if (rm) {
			var a = parseInt(rm[1], 10);
			var b = parseInt(rm[2], 10);
			if (!(a >= 1 && a <= 65535 && b >= 1 && b <= 65535 && a <= b)) {
				invalid = s;
				break;
			}
			pmin = a;
			pmax = b;
		} else if (/^[0-9]+$/.test(s)) {
			var n = parseInt(s, 10);
			if (!(n >= 1 && n <= 65535)) {
				invalid = s;
				break;
			}
			pmin = n;
			pmax = n;
		} else {
			invalid = s;
			break;
		}
		var k = pmin + '-' + pmax;
		if (!seen[k]) {
			seen[k] = true;
			specs.push({ pmin: pmin, pmax: pmax });
		}
	}
	return { specs: specs, invalid: invalid, tooMany: specs.length > 32 };
}

function matchTypeLabel(mt) {
	if (mt === 'domain') return _('Custom Domain');
	if (mt === 'apps') return _('App / Combo');
	if (mt === 'proto_port') return _('Protocol / Ports');
	if (mt === 'category') return _('App Category');
	if (mt === 'dynamic') return _('Dynamic DPI');
	return _('Group Meter');
}

function computeRuleRates(next, prev) {
	var out = {};
	var totUl = 0, totDl = 0;
	if (!next || !prev)
		return { byGrp: out, totalUl: 0, totalDl: 0 };
	var dtMs = Number(next.uptime_ms || 0) - Number(prev.uptime_ms || 0);
	if (!isFinite(dtMs) || dtMs < 500 || dtMs > 60000)
		return { byGrp: out, totalUl: 0, totalDl: 0 };

	var prevByGrp = (prev.audit_mib && prev.audit_mib.by_grp) || {};
	var curGroups = (next.audit_mib && next.audit_mib.groups) || [];
	var dtSec = dtMs / 1000;

	curGroups.forEach(function(g) {
		var p = prevByGrp[String(g.grp)];
		if (!p) return;
		var dUl = Math.max(0, Number(g.ul_bytes || 0) - Number(p.ul_bytes || 0));
		var dDl = Math.max(0, Number(g.dl_bytes || 0) - Number(p.dl_bytes || 0));
		var ulBps = (dUl * 8) / dtSec;
		var dlBps = (dDl * 8) / dtSec;
		out[String(g.grp)] = { ul: ulBps, dl: dlBps };
		if (Number(g.ul_kbps || 0) > 0 || Number(g.dl_kbps || 0) > 0) {
			totUl += ulBps;
			totDl += dlBps;
		}
	});
	return { byGrp: out, totalUl: totUl, totalDl: totDl };
}

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	load: function() {
		return Promise.all([
			callApplimitStatus().catch(function() { return null; }),
			qos.fetchAppCatalog().catch(function() { return { categories: [], apps: [] }; })
		]);
	},

	render: function(loaded) {
		var initData = loaded[0] || {};
		var catalog = loaded[1] || { categories: [], apps: [] };
		var categories = catalog.categories || [];
		var apps = catalog.apps || [];
		var catById = {};
		var catLabelById = {};
		var appById = {};
		categories.forEach(function(c) {
			catById[c.id] = c;
			catLabelById[c.id] = c.name ? _(c.name) : c.id;
		});
		for (var ai = 0; ai < apps.length; ai++) {
			var aa = apps[ai];
			appById[aa.id] = aa;
			if (aa._search == null) {
				var disp = aa.name ? _(aa.name) : aa.id;
				var cname = catLabelById[aa.cat] || aa.cat || '';
				aa._dispName = disp;
				aa._search = (String(aa.name || '') + ' ' + disp + ' ' + String(aa.id || '') + ' ' + cname + ' ' + String(aa.cat || '')).toLowerCase();
			}
		}

		var state = {
			data: initData,
			prevData: null,
			rates: { byGrp: {}, totalUl: 0, totalDl: 0 },
			busy: false
		};
		var canWrite = L.hasViewPermission();
		var liveMount = E('div');
		var triggerRefresh = null;

		function openRuleModal(initial, isEdit) {
			if (!canWrite) return;
			var draft = {
				id: isEdit ? String(initial.id || '') : '',
				enabled: initial && initial.enabled !== false,
				action: (initial && initial.action === 'block') ? 'block' : 'limit',
				name: String((initial && initial.name) || ''),
				match_type: (initial && initial.match_type) || 'domain',
				app_ids: Array.isArray(initial && initial.app_ids) ? initial.app_ids.slice() : [],
				domains: Array.isArray(initial && initial.domains) ? initial.domains.join('\n') : String((initial && initial.domains) || ''),
				category: (initial && initial.category) || 'video_live',
				dynamic_type: (initial && initial.dynamic_type) || 'bt_dpi',
				proto: (initial && initial.proto) || 'udp',
				ports: String((initial && initial.ports) || ''),
				ul_mbps: (initial && Number(initial.ul_kbps || 0) > 0) ? String(Number((Number(initial.ul_kbps) / 1000).toFixed(3))) : '0',
				dl_mbps: (initial && Number(initial.dl_kbps || 0) > 0) ? String(Number((Number(initial.dl_kbps) / 1000).toFixed(3))) : '0',
				schedule_enabled: !!(initial && initial.schedule_enabled),
				schedule_days: String((initial && initial.schedule_days) || '1,2,3,4,5,6,7'),
				schedule_start: String((initial && initial.schedule_start) || '22:00'),
				schedule_end: String((initial && initial.schedule_end) || '07:00'),
				appQuery: '',
				appCat: '',
				saving: false,
				error: ''
			};
			if (draft.match_type === 'legacy')
				draft.match_type = 'domain';

			var modalBody = E('div', { class: 'aq-cat-modal aq-applim-modal' });

			function renderModalBody() {
				var isBlk = (draft.action === 'block');
				var nameInp = E('input', {
					type: 'text',
					maxlength: '48',
					value: draft.name,
					placeholder: isBlk
						? _('e.g., Block Douyin Mall, or Block Short Videos')
						: _('e.g., iQiyi/Youku/Tencent UL 2M, or Baidu Cloud Limit'),
					input: function(ev) { draft.name = ev.target.value; }
				});

				var actionBtns = [
					E('button', {
						type: 'button',
						class: 'aq-applim-action-btn' + (!isBlk ? ' is-limit-active' : ''),
						click: function() {
							draft.action = 'limit';
							draft.error = '';
							renderModalBody();
						}
					}, [qos.icon('bolt', 13), _('DPI Token-Bucket Limit')]),
					E('button', {
						type: 'button',
						class: 'aq-applim-action-btn' + (isBlk ? ' is-block-active' : ''),
						click: function() {
							draft.action = 'block';
							draft.error = '';
							renderModalBody();
						}
					}, [qos.icon('ban', 13), _('Blacklist / Block App (DPI Drop)')])
				];

				/* Segmented match mode selector (reuses native .aq-cat-tabs/.aq-cat-tab) */
				var modeBtns = [
					{ id: 'domain', label: _('Custom Domain(s)') },
					{ id: 'apps', label: _('Select Apps (Multi-Select)') },
					{ id: 'proto_port', label: _('Protocol / Ports (UDP)') },
					{ id: 'category', label: _('App Category') },
					{ id: 'dynamic', label: _('Dynamic (BT / Elephant)') }
				].map(function(m) {
					return E('button', {
						type: 'button',
						class: 'aq-cat-tab' + (draft.match_type === m.id ? ' is-active' : ''),
						click: function() {
							draft.match_type = m.id;
							draft.error = '';
							renderModalBody();
						}
					}, [m.label]);
				});

				/* Mode-specific target section */
				var targetSection = null;
				if (draft.match_type === 'domain') {
					var domCountEl = E('div', { class: 'aq-applim-hint' });
					var updateDomCount = function() {
						var parsed = parseDomainsClient(draft.domains);
						domCountEl.textContent = parsed.length
							? _('Parsed %d valid domain suffixes (auto-matches all subdomains).').format(parsed.length)
							: _('Enter one or more domains (e.g., iqiyi.com, youku.com, v.qq.com, mirrors.tuna.tsinghua.edu.cn).');
					};
					updateDomCount();
					var domArea = E('textarea', {
						rows: '4',
						placeholder: _('One per line or space/comma separated, e.g.:\niqiyi.com\nyouku.com\nv.qq.com'),
						input: function(ev) {
							draft.domains = ev.target.value;
							updateDomCount();
						}
					}, [draft.domains]);
					targetSection = E('div', { class: 'aq-cat-field' }, [
						E('label', {}, [_('Target Domains (TLS SNI / QUIC SNI / HTTP Host Suffix)')]),
						domArea,
						domCountEl
					]);
				} else if (draft.match_type === 'apps') {
					var selSet = {};
					draft.app_ids.forEach(function(id) { selSet[id] = true; });

					var selectedChips = E('div', { class: 'aq-applim-chips' });
					var pickerList = E('div', { class: 'aq-applim-picker' });
					var composing = false;

					function toggleAppId(aid) {
						if (selSet[aid]) {
							delete selSet[aid];
							draft.app_ids = draft.app_ids.filter(function(x) { return x !== aid; });
						} else {
							selSet[aid] = true;
							draft.app_ids.push(aid);
						}
						refreshChipsAndList();
					}

					function refreshChipsAndList() {
						/* Selected chips */
						var chipNodes = draft.app_ids.map(function(aid) {
							var a = appById[aid];
							var lbl = a ? _(a.name) : aid;
							return E('span', { class: 'aq-applim-chip' }, [
								lbl,
								E('button', {
									type: 'button',
									title: _('Remove'),
									click: function() { toggleAppId(aid); }
								}, ['×'])
							]);
						});
						if (!chipNodes.length)
							chipNodes.push(E('span', { class: 'aq-applim-hint' }, [_('No apps selected yet. Check one or more apps below (e.g., iQiyi + Youku + Tencent Video).')]));
						dom.content(selectedChips, chipNodes);

						/* Filter catalog apps (checked apps pinned to top so selections stay visible) */
						var q = (draft.appQuery || '').trim().toLowerCase();
						var filtered = [];
						for (var fi = 0; fi < apps.length; fi++) {
							var fa = apps[fi];
							if (draft.appCat && fa.cat !== draft.appCat) continue;
							if (q && fa._search.indexOf(q) < 0) continue;
							filtered.push(fa);
						}
						if (draft.app_ids.length) {
							filtered.sort(function(a, b) {
								var sa = selSet[a.id] ? 0 : 1;
								var sb = selSet[b.id] ? 0 : 1;
								return sa - sb;
							});
						}

						var rows = filtered.slice(0, 80).map(function(a) {
							var checked = !!selSet[a.id];
							var cname = catLabelById[a.cat] || a.cat;
							var cb = E('input', {
								type: 'checkbox',
								checked: checked ? 'checked' : null,
								click: function(ev) { ev.stopPropagation(); },
								change: function() { toggleAppId(a.id); }
							});
							return E('div', {
								class: 'aq-applim-pick-row' + (checked ? ' is-sel' : ''),
								click: function() { toggleAppId(a.id); }
							}, [
								cb,
								E('span', { class: 'aq-applim-pick-name' }, [a._dispName || a.id]),
								E('span', { class: 'aq-applim-pick-meta' }, [
									_('%s · %d domains / %d ports').format(cname, a.d_cnt || 0, (a.t_cnt || 0) + (a.u_cnt || 0))
								])
							]);
						});
						if (!rows.length)
							rows.push(E('div', { class: 'aq-applim-pick-empty' }, [_('No matching applications found.')]));
						else if (filtered.length > 80)
							rows.push(E('div', { class: 'aq-applim-pick-empty' }, [_('Showing first 80 of %d matches — type to narrow down.').format(filtered.length)]));
						dom.content(pickerList, rows);
					}

					var catFilter = E('select', {
						change: function(ev) { draft.appCat = ev.target.value; refreshChipsAndList(); }
					}, [E('option', { value: '' }, [_('All Categories (%d)').format(apps.length)])].concat(categories.map(function(c) {
						return E('option', { value: c.id, selected: draft.appCat === c.id ? 'selected' : null }, [
							(c.name ? _(c.name) : c.id) + ' (' + (c.count || 0) + ')'
						]);
					})));

					var searchTimer = null;
					var searchInp = E('input', {
						type: 'search',
						value: draft.appQuery,
						placeholder: _('Search apps, e.g., 爱奇艺 / 优酷 / 腾讯视频 / 抖音 / 百度网盘…'),
						compositionstart: function() { composing = true; },
						compositionend: function(ev) { composing = false; draft.appQuery = ev.target.value; refreshChipsAndList(); },
						input: function(ev) {
							if (composing) return;
							draft.appQuery = ev.target.value;
							if (searchTimer) window.clearTimeout(searchTimer);
							searchTimer = window.setTimeout(function() {
								searchTimer = null;
								refreshChipsAndList();
							}, 110);
						}
					});

					var extraDomInp = E('textarea', {
						rows: '2',
						style: 'min-height:54px',
						placeholder: isBlk
							? _('Optional: add extra domains to block together with the selected apps')
							: _('Optional: add extra CDN/PCDN domains to share the same rate-limit pool (e.g., 71.am, v.smtcdns.com)'),
						input: function(ev) { draft.domains = ev.target.value; }
					}, [draft.domains]);

					refreshChipsAndList();
					targetSection = E('div', { class: 'aq-applim-apps-box' }, [
						E('div', { class: 'aq-cat-field' }, [
							E('label', {}, [isBlk ? _('Selected Apps to Block (Multi-Select)') : _('Selected Apps (Share One Group Meter Pool)')]),
							selectedChips
						]),
						E('div', { class: 'aq-cat-toolbar' }, [catFilter, searchInp]),
						pickerList,
						E('div', { class: 'aq-cat-field' }, [
							E('label', {}, [_('Extra Custom Domains (Optional)')]),
							extraDomInp
						])
					]);
				} else if (draft.match_type === 'proto_port') {
					var portHintEl = E('div', { class: 'aq-applim-hint' });
					var updatePortHint = function() {
						var pv = parseCustomPortsClient(draft.ports);
						if (pv.invalid) {
							portHintEl.textContent = _('Invalid port or range: %s (valid: 1–65535, e.g. 443 or 2400-2499).').format(pv.invalid);
							portHintEl.style.color = 'var(--aq-danger, #c62828)';
						} else if (pv.tooMany) {
							portHintEl.textContent = _('Too many port ranges (max 32).');
							portHintEl.style.color = 'var(--aq-danger, #c62828)';
						} else if (pv.specs.length === 0) {
							portHintEl.style.color = '';
							portHintEl.textContent = draft.proto === 'udp'
								? _('Global UDP Fallback: matches all unclassified UDP traffic (including unknown QUIC/P2P/PCDN) while automatically exempting DNS (53), DHCP, NTP, IPsec, VoIP/SRTP, consoles, exempt IPs, and recognized apps.')
								: _('Enter at least one port or port range for TCP (wildcard all-TCP is disabled for safety).');
						} else {
							portHintEl.style.color = '';
							portHintEl.textContent = _('Parsed %d port range(s) — enforced by kmod-airoha-dpi meter (overrides passive category groups 1–10).').format(pv.specs.length);
						}
					};
					updatePortHint();
					var protoSel = E('select', {
						change: function(ev) {
							draft.proto = ev.target.value;
							draft.error = '';
							renderModalBody();
						}
					}, [
						E('option', { value: 'udp', selected: draft.proto === 'udp' ? 'selected' : null }, [_('UDP (All Unclassified UDP or Specific Ports)')]),
						E('option', { value: 'tcp', selected: draft.proto === 'tcp' ? 'selected' : null }, [_('TCP (Specific Ports / Ranges)')]),
						E('option', { value: 'tcp_udp', selected: draft.proto === 'tcp_udp' ? 'selected' : null }, [_('TCP + UDP (Specific Ports / Ranges)')])
					]);
					var portInp = E('input', {
						type: 'text',
						value: draft.ports,
						placeholder: draft.proto === 'udp'
							? _('Leave empty for Global UDP Cap, or enter ports e.g. 443, 3478-3497, 8000-8999')
							: _('Required for TCP, e.g. 443, 2400-2499, 7700-7799'),
						input: function(ev) {
							draft.ports = ev.target.value;
							updatePortHint();
						}
					});
					targetSection = E('div', { class: 'aq-applim-apps-box' }, [
						E('div', { class: 'aq-cat-field' }, [
							E('label', {}, [_('Transport Protocol')]),
							protoSel
						]),
						E('div', { class: 'aq-cat-field' }, [
							E('label', {}, [draft.proto === 'udp' ? _('Target Ports / Ranges (Leave Empty = Global UDP)') : _('Target Ports / Ranges (Comma or Space Separated)')]),
							portInp,
							portHintEl
						])
					]);
				} else if (draft.match_type === 'category') {
					var catSel = E('select', {
						change: function(ev) { draft.category = ev.target.value; }
					}, categories.map(function(c) {
						return E('option', { value: c.id, selected: draft.category === c.id ? 'selected' : null }, [
							_('%s (%d apps)').format(c.name ? _(c.name) : c.id, c.count || 0)
						]);
					}).concat([
						E('option', { value: 'custom', selected: draft.category === 'custom' ? 'selected' : null }, [_('Custom Category')])
					]));
					targetSection = E('div', { class: 'aq-cat-field' }, [
						E('label', {}, [_('Target Application Category (Uses Built-in Groups 1–10)')]),
						catSel,
						E('div', { class: 'aq-applim-hint' }, [_('Applies a shared hardware cap to all apps in this category without consuming any of the 14 custom app/domain slots.')])
					]);
				} else {
					var dynSel = E('select', {
						change: function(ev) { draft.dynamic_type = ev.target.value; }
					}, [
						E('option', { value: 'bt_dpi', selected: draft.dynamic_type === 'bt_dpi' ? 'selected' : null }, [_('BT / WebRTC / UDP P2P Auto-Detection (Group #25)')]),
						E('option', { value: 'elephant', selected: draft.dynamic_type === 'elephant' ? 'selected' : null }, [_('Elephant Bulk Transfers Auto-Detection (Group #26)')])
					]);
					targetSection = E('div', { class: 'aq-cat-field' }, [
						E('label', {}, [_('Target Kernel Dynamic DPI Engine')]),
						dynSel,
						E('div', { class: 'aq-applim-hint' }, [_('Rate-limits dynamically detected BT/P2P or large bulk flows directly in hardware (does not consume the 14 custom slots).')])
					]);
				}

				/* Rate inputs + crisp pill presets (sync active state live without losing input focus) */
				var ulPillSpecs = [0, 1, 2, 5, 10, 20, 50];
				var dlPillSpecs = [0, 2, 5, 10, 20, 50, 100];
				var ulPresets = [];
				var dlPresets = [];
				function syncPills(btns, specs, valStr) {
					var cur = String(Number(valStr || 0));
					btns.forEach(function(b, idx) {
						if (b && b.classList)
							b.classList.toggle('is-active', String(specs[idx]) === cur);
					});
				}
				var ulInp = E('input', {
					type: 'number', min: '0', max: '32767', step: 'any',
					value: draft.ul_mbps,
					placeholder: _('0 = unlimited (e.g. 2)'),
					input: function(ev) { draft.ul_mbps = ev.target.value; syncPills(ulPresets, ulPillSpecs, draft.ul_mbps); }
				});
				var dlInp = E('input', {
					type: 'number', min: '0', max: '32767', step: 'any',
					value: draft.dl_mbps,
					placeholder: _('0 = unlimited (e.g. 20)'),
					input: function(ev) { draft.dl_mbps = ev.target.value; syncPills(dlPresets, dlPillSpecs, draft.dl_mbps); }
				});

				ulPresets = ulPillSpecs.map(function(m) {
					var isCur = String(Number(draft.ul_mbps || 0)) === String(m);
					return E('button', {
						type: 'button',
						class: 'aq-applim-pill' + (isCur ? ' is-active' : ''),
						click: function() { draft.ul_mbps = String(m); ulInp.value = String(m); syncPills(ulPresets, ulPillSpecs, draft.ul_mbps); }
					}, [m === 0 ? _('Unlimited') : (m + 'M')]);
				});
				dlPresets = dlPillSpecs.map(function(m) {
					var isCur = String(Number(draft.dl_mbps || 0)) === String(m);
					return E('button', {
						type: 'button',
						class: 'aq-applim-pill' + (isCur ? ' is-active' : ''),
						click: function() { draft.dl_mbps = String(m); dlInp.value = String(m); syncPills(dlPresets, dlPillSpecs, draft.dl_mbps); }
					}, [m === 0 ? _('Unlimited') : (m + 'M')]);
				});

				var errBox = draft.error ? E('div', { class: 'aq-cat-result is-error' }, [draft.error]) : null;

				var saveBtn = E('button', {
					type: 'button',
					class: 'btn cbi-button ' + (isBlk ? 'cbi-button-remove' : 'cbi-button-apply'),
					disabled: draft.saving ? 'disabled' : null,
					click: function() {
						if (draft.saving) return;
						var ulK = isBlk ? 0 : Math.max(0, Math.min(32767999, Math.round((parseFloat(draft.ul_mbps) || 0) * 1000)));
						var dlK = isBlk ? 0 : Math.max(0, Math.min(32767999, Math.round((parseFloat(draft.dl_mbps) || 0) * 1000)));

						if (draft.match_type === 'domain' && parseDomainsClient(draft.domains).length === 0) {
							draft.error = _('Please enter at least one valid domain (e.g., iqiyi.com).');
							renderModalBody();
							return;
						}
						if (draft.match_type === 'apps' && draft.app_ids.length === 0 && parseDomainsClient(draft.domains).length === 0) {
							draft.error = _('Please select at least one application or enter a custom domain.');
							renderModalBody();
							return;
						}
						if (draft.match_type === 'proto_port') {
							var pv = parseCustomPortsClient(draft.ports);
							if (pv.invalid) {
								draft.error = _('Invalid port or range: %s').format(pv.invalid);
								renderModalBody();
								return;
							}
							if (pv.tooMany) {
								draft.error = _('Too many port ranges (max 32).');
								renderModalBody();
								return;
							}
							if (draft.proto !== 'udp' && pv.specs.length === 0) {
								draft.error = _('Please enter at least one port or range for TCP (e.g., 2400-2499, 7700-7799).');
								renderModalBody();
								return;
							}
						}

						var schedErr = qos.validateScheduleDraft(draft);
						if (schedErr !== true) {
							draft.error = schedErr;
							renderModalBody();
							return;
						}

						draft.saving = true;
						draft.error = '';
						renderModalBody();

						callApplimitSave(
							draft.id,
							draft.enabled,
							draft.name.trim(),
							draft.match_type,
							draft.app_ids.join(' '),
							draft.domains,
							draft.category,
							draft.dynamic_type,
							ulK,
							dlK,
							draft.action,
							draft.proto,
							draft.ports,
							draft.schedule_enabled,
							draft.schedule_days,
							draft.schedule_start,
							draft.schedule_end
						).then(function(res) {
							draft.saving = false;
							if (!res || !res.ok) {
								draft.error = (res && res.error) ? _(res.error) : _('Failed to save rule');
								renderModalBody();
								return;
							}
							ui.hideModal();
							var okMsg;
							if (res.schedule_enabled && !res.schedule_active) {
								okMsg = _('Scheduled rule saved (%s–%s); currently waiting for active time window.').format(draft.schedule_start, draft.schedule_end);
							} else if (res.action === 'block') {
								okMsg = _('App/domain block rule activated in kernel DPI and existing sessions flushed.');
							} else if (res.fast_path) {
								okMsg = _('App/domain rate limit updated live in kmod-airoha-dpi (<5 ms, zero disconnection).');
							} else {
								okMsg = _('App/domain rate-limit rule saved and synced to kmod-airoha-dpi meter.');
							}
							ui.addNotification(null, E('p', {}, [okMsg]), 'info');
							if (triggerRefresh) triggerRefresh();
						}).catch(function(err) {
							draft.saving = false;
							draft.error = _('Save failed: %s').format(err && err.message ? err.message : String(err));
							renderModalBody();
						});
					}
				}, [draft.saving ? _('Applying…') : (isBlk ? _('Save & Block Now') : _('Save & Apply'))]);

				var actionSection = isBlk
					? E('div', { class: 'aq-applim-block-note' }, [
						E('strong', {}, [_('Kernel DPI First-Packet Blocking: ')]),
						_('Matched connections (TLS SNI, QUIC (HTTP/3) SNI, HTTP Host, port/byte signatures, or dynamic BT/Elephant) are dropped immediately in kernel DPI (DoH-proof), existing offloaded sessions are cut off on apply, and none of the 14 custom group meter slots are consumed.')
					])
					: E('div', {}, [
						E('div', { class: 'aq-applim-rate-grid' }, [
							E('div', { class: 'aq-cat-field' }, [
								E('label', {}, [_('Upload Limit (Mbps) · 0 = Unlimited')]),
								ulInp,
								E('div', { class: 'aq-applim-pills' }, ulPresets)
							]),
							E('div', { class: 'aq-cat-field' }, [
								E('label', {}, [_('Download Limit (Mbps) · 0 = Unlimited')]),
								dlInp,
								E('div', { class: 'aq-applim-pills' }, dlPresets)
							])
						]),
						E('div', { class: 'aq-applim-hint', style: 'margin-top:8px' }, [
							_('Enforced by the kmod-airoha-dpi kernel token-bucket meter (/proc/airoha_dpi/group_stats). Active connections are updated seamlessly without dropping TCP/QUIC sessions.')
						])
					]);

				dom.content(modalBody, [
					E('div', { class: 'aq-cat-field' }, [
						E('label', {}, [_('Policy Action')]),
						E('div', { class: 'aq-applim-action-row' }, actionBtns)
					]),
					E('div', { class: 'aq-cat-field' }, [
						E('label', {}, [_('Rule Name (Optional — auto-generated if empty)')]),
						nameInp
					]),
					E('div', { class: 'aq-cat-tabs' }, modeBtns),
					targetSection,
					actionSection,
					qos.renderScheduleEditor(draft, renderModalBody),
					errBox,
					E('div', { class: 'aq-cat-footer' }, [
						E('span'),
						E('div', { style: 'display:flex;gap:8px;flex-wrap:wrap' }, [
							E('button', { type: 'button', class: 'btn cbi-button', click: function() { ui.hideModal(); } }, [_('Cancel')]),
							saveBtn
						])
					])
				]);
			}

			renderModalBody();
			var initBlk = (draft.action === 'block');
			ui.showModal(
				isEdit
					? (initBlk ? _('Edit App / Domain Block Rule') : _('Edit App / Domain Hardware Rate Limit'))
					: (initBlk ? _('Block App / Domain (Blacklist)') : _('Add App / Domain Hardware Rate Limit')),
				[modalBody]
			);
		}

		function renderLive() {
			var d = state.data || {};
			var mib = d.audit_mib || {};
			var dpi = d.dpi || {};
			var ppe = d.ppe || {};
			var rules = d.rules || [];
			var activeLimitedCnt = 0;
			var activeBlockedCnt = 0;
			var waitingSchedCnt = 0;
			var totalHwDrops = 0;
			var totalBlockedPkts = Number(d.blocked_pkts_total || dpi.blocked_pkts || 0);
			var totalBlockedBytes = Number(d.blocked_bytes_total || dpi.blocked_bytes || 0);
			rules.forEach(function(r) {
				if (r.enabled) {
					if (r.schedule_enabled && !r.schedule_active)
						waitingSchedCnt++;
					else if (r.action === 'block')
						activeBlockedCnt++;
					else if (r.ul_kbps > 0 || r.dl_kbps > 0)
						activeLimitedCnt++;
				}
				if (r.action !== 'block') {
					var rUlDrop = Number(r.ul_drops != null ? r.ul_drops : (r.ul_drop || 0));
					var rDlDrop = Number(r.dl_drops != null ? r.dl_drops : (r.dl_drop || 0));
					totalHwDrops += Number(r.drop_pkts != null ? r.drop_pkts : (rUlDrop + rDlDrop));
				}
			});

			var dpiAvail = !!dpi.available;

			var noDpiBanner = !dpiAvail ? E('div', { class: 'aq-cat-result is-error', style: 'margin-bottom:14px' }, [
				E('strong', {}, [_('Pure Hardware QoS Mode (No Kernel DPI): ')]),
				_('kmod-airoha-dpi is not installed or loaded. App/domain rate limiting, DPI blocking, and behavior auditing are disabled; PPE2/QDMA 8-VoQ queues, Port Shaper, and Netfilter DoS remain active.')
			]) : null;

			var qosPausedBanner = (d.qos_enabled === false) ? E('div', { class: 'aq-cat-result is-error', style: 'margin-bottom:14px' }, [
				E('strong', {}, [_('Master QoS Service is Disabled: ')]),
				_('App & domain hardware rate limits and block rules are paused while Master Smart SQM is off. Enable it in Live SQM Cockpit or Per-Device Rate Limiting.')
			]) : null;

			var kmodBlockWarnBanner = (activeBlockedCnt > 0 && dpiAvail && !d.block_supported) ? E('div', { class: 'aq-cat-result is-error', style: 'margin-bottom:14px' }, [
				E('strong', {}, [_('Kernel DPI Module Upgrade Needed: ')]),
				_('Active block rules require kmod-airoha-dpi (DPI block build). Please upgrade the package or firmware so DPI blocking takes effect.')
			]) : null;

			/* KPI Row */
			var engineTone = !dpiAvail ? 'warn' : (!mib.available ? 'danger' : (mib.enabled ? 'good' : 'warn'));
			var engineBadge = !dpiAvail ? _('Hardware Only (No DPI)') : (!mib.available ? _('DPI Meter Offline') : (mib.enabled ? _('DPI Meter Active') : _('Standby')));
			var k1 = qos.card(_('Active App Limits & Blacklist'), qos.badge(engineBadge, engineTone), [
				E('div', { class: 'aq-kpi' }, [
					_('%d limited · %d blocked (%d total)').format(activeLimitedCnt, activeBlockedCnt, rules.length)
				]),
				E('p', { class: 'aq-note' }, [
					_('DPI rules: %d domains (%d blocked) · %d sigs (%d blocked) · QUIC SNI: %s').format(
						dpi.dom_rules || 0,
						dpi.blocked_dom_rules || 0,
						dpi.sig_rules || 0,
						dpi.blocked_sig_rules || 0,
						dpi.audit_quic ? _('On') : _('Off')
					) + (d.router_time && d.router_time.text ? (' · ' + _('Router time: %s').format(d.router_time.text)) : '')
					  + (waitingSchedCnt > 0 ? (' · ' + _('%d waiting schedule').format(waitingSchedCnt)) : '')
				])
			]);

			var slotsUsed = Number(d.custom_slots_used || 0);
			var slotsMax = Number(d.custom_slots_max || 14);
			var k2 = qos.card(_('Custom App / Domain Meter Slots'), qos.badge(_('Groups #11 – #24'), slotsUsed >= 12 ? 'warn' : 'good'), [
				E('div', { class: 'aq-kpi' }, [_('%d / %d slots used').format(slotsUsed, slotsMax)]),
				qos.meterBar(slotsUsed, slotsMax),
				E('p', { class: 'aq-note' }, [
					_('Uses 14 custom app-limit pools (Groups #11–#24) in kmod-airoha-dpi (UL + DL per pool). Block rules, categories, and BT/Elephant do not consume these 14 slots.')
				])
			]);

			var clearBtn = (canWrite && (mib.available || dpi.available)) ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				click: function() {
					callApplimitClearMib().then(function(res) {
						if (res && res.ok === false) {
							ui.addNotification(null, E('p', {}, [_('Clear failed: %s').format(res.error ? _(res.error) : _('unknown error'))]), 'error');
							return;
						}
						ui.addNotification(null, E('p', {}, [_('Cleared kmod-airoha-dpi group traffic, drop, and block counters.')]), 'info');
						if (triggerRefresh) triggerRefresh();
					}).catch(function(err) {
						ui.addNotification(null, E('p', {}, [_('Clear failed: %s').format(err && err.message ? err.message : String(err))]), 'error');
					});
				}
			}, [_('Clear Counters')]) : null;

			var k3 = qos.card(_('Throttled Traffic & Blocked Drops'), clearBtn || qos.badge(_('DPI Meter'), 'info'), [
				E('div', { class: 'aq-kpi' }, [
					'↑ ' + qos.formatBps(state.rates.totalUl) + ' / ↓ ' + qos.formatBps(state.rates.totalDl)
				]),
				E('p', { class: 'aq-note' }, [
					_('Meter rate drops: %d pkts · DPI blocked: %d pkts (%s) · PPE2 flows: %d · Tracked DPI flows: %d').format(
						totalHwDrops || mib.total_drop_pkts || 0,
						totalBlockedPkts,
						qos.formatBytes(totalBlockedBytes),
						(ppe && ppe.entries) || 0,
						(dpi && dpi.flows_tracked) || 0
					)
				])
			]);

			/* Quick Scenario Presets + Add / Block Buttons */
			var presetBtns = QUICK_PRESETS.map(function(p) {
				return E('button', {
					type: 'button',
					class: 'btn cbi-button aq-btn-sm',
					click: function() { openRuleModal(p, false); }
				}, [qos.icon(p.icon, 13), _(p.btnLabel)]);
			});

			var headerActs = canWrite ? E('div', { style: 'display:flex;gap:8px;flex-wrap:wrap' }, [
				E('button', {
					type: 'button',
					class: 'btn cbi-button cbi-button-remove aq-btn-sm',
					click: function() { openRuleModal({ action: 'block', match_type: 'apps', app_ids: [], domains: '', ul_kbps: 0, dl_kbps: 0 }, false); }
				}, [qos.icon('ban', 13), _('+ Block App / Domain')]),
				E('button', {
					type: 'button',
					class: 'btn cbi-button cbi-button-apply aq-btn-sm',
					click: function() { openRuleModal({ action: 'limit', match_type: 'domain', ul_kbps: 2000, dl_kbps: 0 }, false); }
				}, [_('+ Add App / Domain Limit')])
			]) : null;

			var presetCard = (canWrite && dpiAvail) ? qos.card(_('Quick Rate-Limit & Block Presets'), headerActs, [
				E('div', { class: 'aq-applim-presets' }, presetBtns),
				E('p', { class: 'aq-note', style: 'margin:8px 0 0' }, [
					_('Click any preset to pre-fill apps/domains, click "+ Block App / Domain" to blacklist any app or domain immediately, or click "+ Add App / Domain Limit" for custom speed caps.')
				])
			]) : null;

			/* Rules Table */
			var rows = rules.map(function(r) {
				var isBlk = (r.action === 'block');
				var grpRate = (!isBlk && r.grp > 0) ? (state.rates.byGrp[String(r.grp)] || { ul: 0, dl: 0 }) : { ul: 0, dl: 0 };
				var ulText = fmtKbpsCompact(r.ul_kbps);
				var dlText = fmtKbpsCompact(r.dl_kbps);
				var chips = [];
				if (r.match_type === 'apps') {
					(r.app_names || []).slice(0, 4).forEach(function(an) {
						chips.push(E('span', { class: 'aq-cat-chip' }, [_(an)]));
					});
					if ((r.app_names || []).length > 4)
						chips.push(E('span', { class: 'aq-cat-chip' }, ['+' + (r.app_names.length - 4)]));
					if (r.resolved_domain_count > 0 || r.port_count > 0)
						chips.push(E('span', { class: 'aq-cat-chip aq-mono' }, [_('%d domains · %d ports').format(r.resolved_domain_count || 0, r.port_count || 0)]));
				} else if (r.match_type === 'domain') {
					(r.resolved_domains_preview || r.domains || []).slice(0, 4).forEach(function(dm) {
						chips.push(E('span', { class: 'aq-cat-chip aq-mono' }, [dm]));
					});
					if ((r.resolved_domain_count || 0) > 4)
						chips.push(E('span', { class: 'aq-cat-chip' }, [_('+%d domains').format(r.resolved_domain_count - 4)]));
				} else if (r.match_type === 'proto_port') {
					if (r.wildcard_udp) {
						chips.push(E('span', { class: 'aq-cat-chip' }, [_('All UDP (Unclassified)')]));
						chips.push(E('span', { class: 'aq-cat-chip' }, [_('Auto-Exempt: DNS/NTP/VoIP/Apps')]));
					} else {
						chips.push(E('span', { class: 'aq-cat-chip' }, [r.proto === 'tcp_udp' ? 'TCP/UDP' : String(r.proto || 'udp').toUpperCase()]));
						var ptoks = String(r.ports || '').split(/,\s*/).filter(Boolean);
						ptoks.slice(0, 4).forEach(function(pt) {
							chips.push(E('span', { class: 'aq-cat-chip aq-mono' }, [pt]));
						});
						if (ptoks.length > 4)
							chips.push(E('span', { class: 'aq-cat-chip' }, ['+' + (ptoks.length - 4)]));
					}
				} else {
					chips.push(E('span', { class: 'aq-cat-chip' }, [_(r.target_summary || r.category || r.dynamic_type || r.legacy_label || '—')]));
				}

				var toggleCb = E('input', {
					type: 'checkbox',
					checked: r.enabled ? 'checked' : null,
					disabled: (!canWrite || (!dpiAvail && !r.enabled)) ? 'disabled' : null,
					change: function(ev) {
						var want = !!ev.target.checked;
						toggleCb.disabled = true;
						callApplimitToggle(r.id, want).then(function(res) {
							toggleCb.disabled = false;
							if (!res || !res.ok) {
								ev.target.checked = !want;
								ui.addNotification(null, E('p', {}, [_('Toggle failed: %s').format((res && res.error) || '')]), 'error');
								return;
							}
							if (triggerRefresh) triggerRefresh();
						}).catch(function(err) {
							toggleCb.disabled = false;
							ev.target.checked = !want;
							ui.addNotification(null, E('p', {}, [err.message || String(err)]), 'error');
						});
					}
				});

				var isWaitingSched = !!(r.enabled && r.schedule_enabled && !r.schedule_active);
				var hwSlotEl;
				if (isWaitingSched) {
					hwSlotEl = E('div', { class: 'aq-mono' }, [
						E('span', { class: 'aq-sched-tag is-waiting' }, [qos.icon('pause', 12), _('Waiting Schedule')]),
						E('div', { class: 'aq-note', style: 'margin:2px 0 0;font-size:11px' }, [
							_('No meter slot used')
						])
					]);
				} else if (isBlk) {
					hwSlotEl = r.enabled
						? E('div', { class: 'aq-mono' }, [
							E('span', { class: 'aq-block-tag' }, [qos.icon('ban', 12), _('DPI Block')]),
							E('div', { class: 'aq-note', style: 'margin:2px 0 0;font-size:11px' }, [
								r.grp > 0 ? _('Group #%d blocked').format(r.grp) : _('No meter slot used')
							])
						])
						: E('span', { class: 'aq-note', style: 'margin:0' }, [_('Disabled')]);
				} else {
					hwSlotEl = (r.enabled && r.grp > 0)
						? E('div', { class: 'aq-mono' }, [
							E('strong', {}, [_('Group #%d').format(r.grp)]),
							E('div', { class: 'aq-note', style: 'margin:2px 0 0;font-size:11px' }, [
								_('kmod-airoha-dpi meter')
							])
						])
						: E('span', { class: 'aq-note', style: 'margin:0' }, [r.enabled ? _('Waiting Apply') : _('Disabled')]);
				}

				var ulDrops = Number(r.ul_drops != null ? r.ul_drops : (r.ul_drop || 0));
				var dlDrops = Number(r.dl_drops != null ? r.dl_drops : (r.dl_drop || 0));
				var dropTot = Number(r.drop_pkts != null ? r.drop_pkts : (ulDrops + dlDrops));
				var trafficCell;
				if (isBlk) {
					var bPkts = Number(r.blocked_pkts || 0);
					var bBytes = Number(r.blocked_bytes || 0);
					trafficCell = E('td', { class: 'aq-mono' }, [
						bPkts > 0
							? E('div', { class: 'aq-applim-drop' }, [_('DPI blocked: %d pkts (%s)').format(bPkts, qos.formatBytes(bBytes))])
							: E('span', { class: 'aq-note', style: 'margin:0' }, [_('0 pkts blocked')])
					]);
				} else {
					var dropNote = dropTot > 0
						? E('div', { class: 'aq-applim-drop' }, [
							_('Meter dropped: %d pkts (↑%d / ↓%d)').format(dropTot, ulDrops, dlDrops)
						])
						: null;
					trafficCell = E('td', { class: 'aq-mono' }, [
						E('div', {}, ['↑ ' + qos.formatBytes(r.ul_bytes || 0) + ' / ↓ ' + qos.formatBytes(r.dl_bytes || 0)]),
						dropNote
					]);
				}

				return E('tr', { style: (r.enabled && !isWaitingSched) ? '' : 'opacity:0.65' }, [
					E('td', { style: 'text-align:center' }, [toggleCb]),
					E('td', { class: 'aq-wrap' }, [
						E('div', { style: 'display:flex;align-items:center;gap:6px;flex-wrap:wrap' }, [
							E('strong', {}, [r.name || r.id]),
							isBlk ? E('span', { class: 'aq-block-tag' }, [qos.icon('ban', 12), _('Blocked')]) : null,
							E('span', { class: 'aq-dev-src' + (r.match_type === 'domain' ? ' is-dhcp' : ((r.match_type === 'apps' || r.match_type === 'proto_port') ? ' is-alias' : '')) }, [matchTypeLabel(r.match_type)]),
							qos.scheduleBadge(r)
						]),
						E('div', { class: 'aq-cat-chips', style: 'margin-top:4px' }, chips)
					]),
					E('td', {}, [hwSlotEl]),
					E('td', { class: 'aq-mono' }, [
						isBlk
							? E('span', { class: 'aq-block-tag' }, [_('Blocked')])
							: (ulText ? E('span', { class: 'aq-limit-tag' }, ['↑ ' + ulText]) : E('span', { class: 'aq-note', style: 'margin:0' }, [_('Unlimited')]))
					]),
					E('td', { class: 'aq-mono' }, [
						isBlk
							? E('span', { class: 'aq-block-tag' }, [_('Blocked')])
							: (dlText ? E('span', { class: 'aq-limit-tag' }, ['↓ ' + dlText]) : E('span', { class: 'aq-note', style: 'margin:0' }, [_('Unlimited')]))
					]),
					E('td', { class: 'aq-mono' }, [
						isBlk
							? E('span', { class: 'aq-note', style: 'margin:0' }, ['—'])
							: E('div', {}, [
								E('div', { style: grpRate.ul > 0 ? 'color:var(--aq-accent);font-weight:600' : 'color:var(--aq-muted)' }, ['↑ ' + qos.formatBps(grpRate.ul)]),
								E('div', { style: grpRate.dl > 0 ? 'color:var(--aq-good);font-weight:600' : 'color:var(--aq-muted)' }, ['↓ ' + qos.formatBps(grpRate.dl)])
							])
					]),
					trafficCell,
					canWrite ? E('td', {}, [
						E('div', { style: 'display:flex;gap:6px;flex-wrap:wrap' }, [
							E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm',
								disabled: !dpiAvail ? 'disabled' : null,
								click: function() { openRuleModal(r, true); }
							}, [_('Edit')]),
							E('button', {
								type: 'button',
								class: 'btn cbi-button cbi-button-remove aq-btn-sm',
								click: function() {
									var confirmMsg = isBlk
										? _('Remove block rule "%s" and restore traffic?').format(r.name || r.id)
										: _('Delete app/domain rate limit "%s"?').format(r.name || r.id);
									if (!window.confirm(confirmMsg))
										return;
									callApplimitDelete(r.id).then(function(res) {
										if (!res || !res.ok) {
											ui.addNotification(null, E('p', {}, [_('Delete failed: %s').format((res && res.error) || '')]), 'error');
											return;
										}
										ui.addNotification(null, E('p', {}, [
											isBlk
												? _('Removed block rule "%s" and restored access.').format(r.name || r.id)
												: _('Removed rate limit "%s".').format(r.name || r.id)
										]), 'info');
										if (triggerRefresh) triggerRefresh();
									}).catch(function(err) {
										ui.addNotification(null, E('p', {}, [err.message || String(err)]), 'error');
									});
								}
							}, [_('Delete')])
						])
					]) : null
				]);
			});

			if (!rows.length) {
				rows.push(E('tr', {}, [
					E('td', { colspan: canWrite ? 8 : 7, class: 'aq-note' }, [
						_('No app or domain rate-limit or block rules configured yet. Click "+ Block App / Domain" to blacklist an app, or pick a quick preset above.')
					])
				]));
			}

			var tableCard = qos.card(_('App & Domain Rate-Limit & Blacklist Rules'),
				qos.badge(_('%d rules').format(rules.length), (activeLimitedCnt > 0 || activeBlockedCnt > 0) ? 'good' : ''),
				[
					E('div', { class: 'aq-table-wrap' }, [
						E('table', { class: 'aq-table' }, [
							E('thead', {}, [
								E('tr', {}, [
									E('th', { style: 'width:48px;text-align:center' }, [_('On')]),
									E('th', {}, [_('Rule & Matched Apps / Domains')]),
									E('th', {}, [_('Engine / Pool')]),
									E('th', {}, [_('Upload Policy')]),
									E('th', {}, [_('Download Policy')]),
									E('th', {}, [_('Live Speed')]),
									E('th', {}, [_('Total Traffic & Drops')]),
									canWrite ? E('th', {}, [_('Action')]) : null
								])
							]),
							E('tbody', {}, rows)
						])
					])
				]);

			dom.content(liveMount, [
				noDpiBanner,
				qosPausedBanner,
				kmodBlockWarnBanner,
				qos.guideCard(_('How to Use (App & Domain Rate Limiting & Blacklist)'), [
					_('1. Token-Bucket Rate Limit: Click a Quick Preset or "+ Add App / Domain Limit" to cap upload/download speed of any domain, single app, or multi-app combo via the kmod-airoha-dpi kernel token-bucket meter.'),
					_('2. App / Domain Blacklist (Block): Click "+ Block App / Domain" (or switch Policy Action to Blacklist in the editor) to immediately block any app, custom domain, entire app category, or BT/P2P at the first packet via kernel DPI (DoH-proof, supports TLS & QUIC (HTTP/3) SNI, zero custom meter slots consumed).'),
					_('3. Instant Effect & Reversibility: Enabling a block rule immediately flushes matching offloaded sessions to cut off active connections; toggling it off or deleting it restores access within seconds.'),
					_('4. Scheduled Windows: Both rate limits and block rules support weekly time schedules (including overnight ranges like 22:00–07:00). Outside the scheduled window, rules pause automatically and free their meter slot.')
				]),
				E('div', { class: 'aq-grid' }, [k1, k2, k3]),
				presetCard,
				tableCard
			]);
		}

		renderLive();

		var pageEl = qos.setupLivePage(
			_('App & Domain Rate Limiting & Blacklist'),
			_('Rate-limit any domain or app combo via kmod-airoha-dpi token-bucket meters (/proc/airoha_dpi/group_stats), or blacklist/block unwanted apps, domains, categories, and BT/P2P directly in kernel first-packet DPI.'),
			liveMount,
			function(next) {
				if (next && next.ok) {
					state.rates = computeRuleRates(next, state.data);
					state.prevData = state.data;
					state.data = next;
					renderLive();
				}
			},
			null,
			{
				interval: 4,
				skipInitialFetch: true,
				fetcher: function() { return callApplimitStatus(); },
				extraControls: [
					function(refresh) {
						triggerRefresh = refresh;
						return E('a', {
							href: L.url('admin/network/airoha_qos/hosts'),
							class: 'btn cbi-button aq-btn-sm'
						}, [_('Per-Device Limits ↗')]);
					}
				]
			}
		);
		/* Ensure latest common.css cache-buster even if browser held an older common.js */
		var cssLink = document.getElementById('airoha-qos-css');
		var wantHref = L.resource('airoha-qos/common.css') + '?v=' + (qos.CSS_VER || '20261222b');
		if (cssLink && cssLink.getAttribute('href') !== wantHref)
			cssLink.setAttribute('href', wantHref);
		return pageEl;
	}
});
