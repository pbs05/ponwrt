// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require dom';
'require rpc';
'require ui';
'require view';
'require airoha-qos.common as qos';
'require airoha-qos.npu_hook as npuHook';
'require airoha-qos.audit_nas as nasArchiver';
'require airoha-qos.audit_syslog as syslog';

/* Resilient RPC fallbacks so a stale browser-cached common.js after sysupgrade never breaks the page. */
function auditDecl(method, params) {
	var spec = { object: 'luci.airoha-qos', method: method, expect: { '': {} }, reject: true };
	if (params) spec.params = params;
	return rpc.declare(spec);
}
var callAuditStatus = (qos && typeof qos.callAuditStatus === 'function')
	? qos.callAuditStatus : auditDecl('audit_status');
var callAuditEvents = auditDecl('audit_events', ['q', 'device', 'grp', 'source', 'window_sec', 'limit', 'offset', 'ts_from', 'ts_to']);
var callAuditClear = (qos && typeof qos.callAuditClear === 'function')
	? qos.callAuditClear : auditDecl('audit_clear', ['scope']);
var callAuditSaveConfig = (qos && typeof qos.callAuditSaveConfig === 'function')
	? qos.callAuditSaveConfig : auditDecl('audit_save_config', ['enabled', 'quic_sni', 'dns_audit', 'storage_mode', 'usb_path', 'retain_days']);
var callAuditSetDeviceName = (qos && typeof qos.callAuditSetDeviceName === 'function')
	? qos.callAuditSetDeviceName : auditDecl('audit_set_device_name', ['mac', 'name']);

var SVG_NS = 'http://www.w3.org/2000/svg';
var VIZ_COLORS = [
	'var(--v-chart-1, #059669)', 'var(--v-chart-2, #2e63ff)', 'var(--v-chart-3, #d97706)', 'var(--v-chart-4, #0891b2)',
	'var(--v-chart-5, #7c3aed)', 'var(--v-chart-6, #be123c)', 'var(--v-text-2, #475569)', 'var(--v-text-3, #64748b)'
];

function svgEl(tag, attrs, children) {
	var el = document.createElementNS
		? document.createElementNS(SVG_NS, tag)
		: E(tag, {});
	if (attrs) {
		Object.keys(attrs).forEach(function(k) {
			var v = attrs[k];
			if (v == null || v === false) return;
			if (typeof v === 'function') {
				if (el.addEventListener) el.addEventListener(k, v);
			} else if (el.setAttribute) {
				el.setAttribute(k, String(v));
			}
		});
	}
	if (children) {
		(Array.isArray(children) ? children : [children]).forEach(function(c) {
			if (c == null || c === false) return;
			if (typeof c === 'string' || typeof c === 'number') {
				if (document.createTextNode && el.appendChild)
					el.appendChild(document.createTextNode(String(c)));
				else if (el.children)
					el.children.push(String(c));
			} else if (el.appendChild) {
				el.appendChild(c);
			}
		});
	}
	return el;
}

function auditSourceLabel(src) {
	if (src === 'quic_sni') return _('QUIC SNI');
	if (src === 'audit_sni') return _('Audit SNI');
	if (src === 'audit_dns') return _('DNS Query');
	return qos.sourceLabel(src);
}

function formatClock(tsSec) {
	if (!tsSec || !isFinite(Number(tsSec)))
		return '—';
	var d = new Date(Number(tsSec) * 1000);
	var pad = function(n) { return n < 10 ? ('0' + n) : String(n); };
	var now = new Date();
	var timeStr = pad(d.getHours()) + ':' + pad(d.getMinutes()) + ':' + pad(d.getSeconds());
	if (d.getDate() === now.getDate() && d.getMonth() === now.getMonth() && d.getFullYear() === now.getFullYear())
		return timeStr;
	return pad(d.getMonth() + 1) + '-' + pad(d.getDate()) + ' ' + timeStr;
}

function formatShortTime(tsSec) {
	if (!tsSec || !isFinite(Number(tsSec)))
		return '';
	var d = new Date(Number(tsSec) * 1000);
	var pad = function(n) { return n < 10 ? ('0' + n) : String(n); };
	return pad(d.getHours()) + ':' + pad(d.getMinutes()) + ':' + pad(d.getSeconds());
}

function formatIsoTime(tsSec) {
	if (!tsSec || !isFinite(Number(tsSec)))
		return '';
	var d = new Date(Number(tsSec) * 1000);
	var pad = function(n) { return n < 10 ? ('0' + n) : String(n); };
	return d.getFullYear() + '-' + pad(d.getMonth() + 1) + '-' + pad(d.getDate()) + ' ' +
		pad(d.getHours()) + ':' + pad(d.getMinutes()) + ':' + pad(d.getSeconds());
}

function csvCell(v) {
	var s = String(v == null ? '' : v);
	if (/[",\r\n]/.test(s))
		return '"' + s.replace(/"/g, '""') + '"';
	return s;
}

function isIpv4Addr(ip) {
	return !!(ip && ip.indexOf('.') > 0 && ip.indexOf(':') < 0);
}

function formatSmartDeviceName(rec) {
	if (!rec) return '';
	if ((rec.source === 'fingerprint' || rec.source === 'oui') && rec.label)
		return _(rec.label) + (rec.suffix ? (' (' + rec.suffix + ')') : '');
	return rec.name || '';
}

function deviceSourceLabel(source) {
	if (source === 'alias') return _('Alias');
	if (source === 'dhcp') return _('DHCP');
	if (source === 'fingerprint') return _('Auto');
	if (source === 'oui') return _('Vendor');
	return '';
}

function deviceSourceBadge(source) {
	var txt = deviceSourceLabel(source);
	if (!txt) return null;
	var cls = 'aq-dev-src' + (source === 'alias' ? ' is-alias' : (source === 'dhcp' ? ' is-dhcp' : (source === 'fingerprint' ? ' is-fp' : '')));
	return E('span', { class: cls }, [txt]);
}

function resolveDevice(mac, ip, hints, devNames, fallbackObj) {
	var m = String(mac || '').toLowerCase();
	var ipL = String(ip || '').toLowerCase();
	var dn = (m && devNames && devNames[m]) || (ipL && devNames && devNames[ipL]) || null;
	var rec = (m && hints && hints[m]) || (hints && hints._byIp && hints._byIp[ipL]) || null;
	if (!m && rec && rec.mac) {
		m = rec.mac;
		if (!dn && devNames && devNames[m])
			dn = devNames[m];
	}
	var fb = (!dn && fallbackObj && (fallbackObj.display_name || fallbackObj.name_label))
		? { name: fallbackObj.display_name, label: fallbackObj.name_label, suffix: fallbackObj.name_suffix, source: fallbackObj.name_source, ip: fallbackObj.ipv4 || fallbackObj.ip }
		: null;
	var srcRec = dn || fb;
	var ipv4 = (srcRec && isIpv4Addr(srcRec.ip) ? srcRec.ip : '') ||
		(isIpv4Addr(ip) ? ip : '') ||
		((rec && rec.ips) ? (rec.ips.filter(isIpv4Addr)[0] || '') : '');
	var dispIp = ipv4 || ip || '';

	var name = '';
	var source = 'ip';
	var rawAlias = '';
	if (srcRec && srcRec.source === 'alias' && srcRec.name) {
		name = srcRec.name;
		source = 'alias';
		rawAlias = srcRec.name;
	} else if (srcRec && srcRec.source === 'dhcp' && srcRec.name) {
		name = srcRec.name;
		source = 'dhcp';
	} else if (rec && rec.name) {
		name = rec.name;
		source = 'dhcp';
	} else if (srcRec && (srcRec.source === 'fingerprint' || srcRec.source === 'oui')) {
		name = formatSmartDeviceName(srcRec);
		source = srcRec.source;
	} else if (srcRec && srcRec.name && srcRec.name !== dispIp && srcRec.name !== m) {
		name = srcRec.name;
		source = srcRec.source || 'ip';
	}

	return {
		mac: m,
		ip: dispIp,
		ipv4: ipv4,
		name: name,
		source: name ? source : 'ip',
		rawAlias: rawAlias
	};
}

function groupDisplayName(grp, groupMeta, fallbackLabel) {
	var m = groupMeta && groupMeta[String(grp)];
	if (m && m.name)
		return _(m.name);
	if (fallbackLabel)
		return _(fallbackLabel);
	return grp > 0 ? _('Group #%d').format(grp) : _('Unassigned');
}

function truncLabel(str, maxChars) {
	var s = String(str || '');
	return s.length > maxChars ? (s.slice(0, maxChars - 1) + '…') : s;
}

function fmtKbpsShort(kbps) {
	var n = Number(kbps || 0);
	if (!isFinite(n) || n <= 0) return '';
	if (n >= 1000000) return (n / 1000000).toFixed(2).replace(/\.?0+$/, '') + 'G';
	if (n >= 1000) return (n / 1000).toFixed(1).replace(/\.0$/, '') + 'M';
	return Math.round(n) + 'K';
}

function formatGroupLimitSummary(ulKbps, dlKbps) {
	var parts = [];
	if (Number(ulKbps || 0) > 0) parts.push('↑' + fmtKbpsShort(ulKbps));
	if (Number(dlKbps || 0) > 0) parts.push('↓' + fmtKbpsShort(dlKbps));
	return parts.join(' / ');
}

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	load: function() {
		return Promise.all([
			callAuditStatus().catch(function() { return null; }),
			qos.callHostHints().catch(function() { return {}; })
		]);
	},

	render: function(loaded) {
		/* Ensure latest common.css cache-buster even if browser held an older common.js */
		var wantHref = L.resource('airoha-qos/common.css') + '?v=' + (qos.CSS_VER || '20261222b');
		var cssLink = document.head && document.head.querySelector('link[href*="airoha-qos/common.css"]');
		if (cssLink && cssLink.getAttribute('href') !== wantHref)
			cssLink.setAttribute('href', wantHref);

		var initStatus = loaded[0] || {};
		var hints = qos.normalizeHints(loaded[1]);

		var state = {
			tab: 'visual',
			status: initStatus,
			prevStatus: null,
			rates: {},
			totalUlBps: 0,
			totalDlBps: 0,
			history: [],
			events: (initStatus && initStatus.recent_events) || [],
			eventsDevices: (initStatus && (initStatus.log_device_groups || initStatus.devices)) || [],
			eventsTargets: [],
			eventsTimeline: null,
			eventsTotal: (initStatus && initStatus.ring_summary && initStatus.ring_summary.total_in_ring) || 0,
			eventsRingCount: (initStatus && initStatus.ring_summary && initStatus.ring_summary.total_in_ring) || 0,
			eventsLoading: false,
			logViewMode: 'by_device',
			logSort: 'recent',
			drillViewMode: 'timeline',
			filterQ: '',
			filterDev: '',
			filterGrp: 0,
			filterSrc: '',
			filterWin: 0,
			filterTsFrom: 0,
			filterTsTo: 0,
			pageOffset: 0,
			pageLimit: 100,
			exporting: false,
			savingCfg: false,
			cfgDirty: false,
			cfgDraft: null
		};

		/* Single floating tooltip attached to body */
		var tipEl = E('div', { class: 'aq-viz-tip' });
		if (document.body && document.body.appendChild)
			document.body.appendChild(tipEl);

		function showTip(ev, title, lines) {
			if (!tipEl) return;
			dom.content(tipEl, [
				E('strong', {}, [title]),
				E('div', { class: 'aq-tip-sub' }, (lines || []).map(function(ln) { return E('div', {}, [ln]); }))
			]);
			tipEl.style.display = 'block';
			if (ev && typeof ev.clientX === 'number') {
				var x = ev.clientX + 14;
				var y = ev.clientY + 14;
				var vw = window.innerWidth || 1200;
				var vh = window.innerHeight || 800;
				if (x + 260 > vw) x = Math.max(8, ev.clientX - 250);
				if (y + 110 > vh) y = Math.max(8, ev.clientY - 100);
				tipEl.style.left = x + 'px';
				tipEl.style.top = y + 'px';
			}
		}

		function hideTip() {
			if (tipEl) tipEl.style.display = 'none';
		}

		var liveMount = E('div');
		var npuBadgeMount = E('span', { style: 'display:inline-flex;align-items:center' });
		var refreshNpuBadge = npuHook.mountBadge(npuBadgeMount, ['dpi'], _('OpenNPU DPI'));
		var kpiMount = E('div');
		var tabBarMount = E('div');
		var filterBarMount = E('div');
		var tabBodyMount = E('div');
		var cfgMount = E('div');
		var nasExp = nasArchiver.create();
		nasExp.refresh(initStatus);
		var exporter = syslog.create();
		exporter.refresh(initStatus);
		var lastRefresh = null;
		var canWriteView = L.hasViewPermission();

		function devNamesMap() {
			return (state.status && state.status.device_names) || {};
		}

		function openRenameModal(mac, devInfo) {
			if (!canWriteView || !mac) return;
			var initialVal = (devInfo && devInfo.rawAlias) ? devInfo.rawAlias : ((devInfo && devInfo.name && devInfo.source !== 'ip') ? devInfo.name : '');
			var nameInp = E('input', {
				type: 'text',
				value: initialVal,
				maxlength: '40',
				placeholder: _('e.g., Living Room TV, Dad Phone, Work PC'),
				style: 'width:100%;box-sizing:border-box;padding:7px 10px;border:1px solid var(--aq-border-2);border-radius:var(--aq-radius-ctl,6px);background:var(--aq-surface-2,var(--aq-surface));color:var(--aq-text);font-size:13px'
			});

			function submitRename(newName) {
				var clean = String(newName == null ? '' : newName).trim();
				callAuditSetDeviceName(mac, clean).then(function(res) {
					if (!res || !res.ok) {
						ui.addNotification(null, E('p', {}, [_('Failed to rename device: %s').format((res && res.error) ? _(res.error) : _('unknown error'))]), 'error');
						return;
					}
					ui.hideModal();
					ui.addNotification(null, E('p', {}, [
						clean ? _('Device name updated: %s').format(clean) : _('Custom alias cleared; restored automatic device naming.')
					]), 'info');
					if (lastRefresh) lastRefresh();
					if (state.tab === 'logs' || hasActiveFilters()) fetchEvents();
				}).catch(function(err) {
					ui.addNotification(null, E('p', {}, [_('Failed to rename device: %s').format(err && err.message ? err.message : String(err))]), 'error');
				});
			}

			nameInp.addEventListener('keydown', function(ev) {
				if (ev.key === 'Enter') {
					ev.preventDefault();
					submitRename(nameInp.value);
				}
			});

			var metaLine = (devInfo && devInfo.ip ? (devInfo.ip + ' · ') : '') + mac;
			var btns = [
				E('button', { type: 'button', class: 'btn cbi-button', click: function() { ui.hideModal(); } }, [_('Cancel')])
			];
			if (devInfo && devInfo.rawAlias) {
				btns.push(E('button', {
					type: 'button',
					class: 'btn cbi-button',
					click: function() { submitRename(''); }
				}, [_('Restore Auto Name')]));
			}
			btns.push(E('button', {
				type: 'button',
				class: 'btn cbi-button cbi-button-apply',
				click: function() { submitRename(nameInp.value); }
			}, [_('Save Name')]));

			ui.showModal(_('Rename LAN Device'), [
				E('div', { style: 'display:flex;flex-direction:column;gap:10px;min-width:min(360px,82vw)' }, [
					E('div', { class: 'aq-mono aq-note', style: 'margin:0' }, [metaLine]),
					E('label', { style: 'font-weight:600;font-size:12.5px;margin:0' }, [_('Custom Device Name')]),
					nameInp,
					E('p', { class: 'aq-note', style: 'margin:0;line-height:1.5' }, [
						_('Saved persistently across reboots and applied immediately across charts, Sankey flows, audit logs, and CSV exports. Clear the name to revert to DHCP / automatic fingerprint detection.')
					]),
					E('div', { style: 'display:flex;justify-content:flex-end;gap:8px;flex-wrap:wrap;margin-top:4px' }, btns)
				])
			]);
			window.setTimeout(function() {
				if (nameInp && nameInp.focus) {
					nameInp.focus();
					if (nameInp.select) nameInp.select();
				}
			}, 30);
		}

		function makeRenameBtn(mac, devInfo) {
			if (!canWriteView || !mac) return null;
			return E('button', {
				type: 'button',
				class: 'aq-rename-btn',
				title: _('Rename device'),
				click: function(ev) {
					ev.preventDefault();
					ev.stopPropagation();
					openRenameModal(mac, devInfo);
				}
			}, [qos.icon('edit', 12)]);
		}

		function hasActiveFilters() {
			return !!(state.filterQ || state.filterDev || state.filterGrp || state.filterSrc || state.filterWin || state.filterTsFrom || state.filterTsTo);
		}

		function syncDraftFromStatus(st) {
			if (!st || !st.config || state.cfgDirty)
				return;
			state.cfgDraft = {
				enabled: !!st.config.enabled,
				quic_sni: !!st.config.quic_sni,
				dns_audit: !!st.config.dns_audit,
				storage_mode: st.config.storage_mode || 'auto',
				usb_path: st.config.usb_path || '',
				retain_days: Number(st.config.retain_days || 7)
			};
		}
		syncDraftFromStatus(initStatus);

		function computeRates(next, prev) {
			var nextMap = {};
			var totUl = 0, totDl = 0;
			var topGrp = 0, topBps = 0;
			var curMib = (next && next.audit_mib) || {};
			var prevMib = (prev && prev.audit_mib) || {};
			var dtMs = (next && prev && next.uptime_ms != null && prev.uptime_ms != null)
				? (Number(next.uptime_ms) - Number(prev.uptime_ms)) : 0;

			if (dtMs >= 500 && dtMs <= 60000 && curMib.available && prevMib.available) {
				var dtSec = dtMs / 1000;
				(curMib.groups || []).forEach(function(g) {
					var p = (prevMib.by_grp || {})[String(g.grp)];
					if (!p) return;
					var dUl = Math.max(0, Number(g.ul_bytes || 0) - Number(p.ul_bytes || 0));
					var dDl = Math.max(0, Number(g.dl_bytes || 0) - Number(p.dl_bytes || 0));
					var ulBps = (dUl * 8) / dtSec;
					var dlBps = (dDl * 8) / dtSec;
					nextMap[String(g.grp)] = { ul: ulBps, dl: dlBps };
					totUl += ulBps;
					totDl += dlBps;
					if (ulBps + dlBps > topBps) {
						topBps = ulBps + dlBps;
						topGrp = g.grp;
					}
				});
			}
			state.rates = nextMap;
			state.totalUlBps = totUl;
			state.totalDlBps = totDl;

			if (next && next.queried_at) {
				state.history.push({
					ts: Number(next.queried_at),
					ulBps: totUl,
					dlBps: totDl,
					topGrp: topGrp,
					topBps: topBps
				});
				if (state.history.length > 36)
					state.history.shift();
			}
		}

		var eventsReqSeq = 0;

		function fetchEvents() {
			var reqSeq = ++eventsReqSeq;
			state.eventsLoading = true;
			var lim = state.tab === 'visual' ? 12 : state.pageLimit;
			var off = state.tab === 'visual' ? 0 : state.pageOffset;
			return callAuditEvents(
				state.filterQ,
				state.filterDev,
				Number(state.filterGrp || 0),
				state.filterSrc,
				Number(state.filterWin || 0),
				lim,
				off,
				Number(state.filterTsFrom || 0),
				Number(state.filterTsTo || 0)
			).then(function(res) {
				if (reqSeq !== eventsReqSeq)
					return;
				state.eventsLoading = false;
				if (res && res.ok) {
					state.events = res.items || [];
					state.eventsTotal = Number(res.total || 0);
					state.eventsRingCount = Number(res.ring_count || 0);
					if (Array.isArray(res.device_groups))
						state.eventsDevices = res.device_groups;
					if (Array.isArray(res.target_groups))
						state.eventsTargets = res.target_groups;
					if (res.device_timeline !== undefined)
						state.eventsTimeline = res.device_timeline;
				}
				if (state.tab === 'logs' || state.tab === 'visual')
					renderTabBody();
			}).catch(function() {
				if (reqSeq !== eventsReqSeq)
					return;
				state.eventsLoading = false;
				if (state.tab === 'logs' || state.tab === 'visual')
					renderTabBody();
			});
		}

		function applyVisualFilter(patch, switchToLogs) {
			if (patch.reset) {
				state.filterQ = '';
				state.filterDev = '';
				state.filterGrp = 0;
				state.filterSrc = '';
				state.filterWin = 0;
				state.filterTsFrom = 0;
				state.filterTsTo = 0;
			}
			if (patch.q !== undefined) state.filterQ = String(patch.q);
			if (patch.device !== undefined) {
				state.filterDev = String(patch.device);
				if (patch.drillMode)
					state.drillViewMode = patch.drillMode;
			}
			if (patch.grp !== undefined) state.filterGrp = Number(patch.grp || 0);
			if (patch.source !== undefined) state.filterSrc = String(patch.source);
			if (patch.window_sec !== undefined) {
				state.filterWin = Number(patch.window_sec || 0);
				state.filterTsFrom = 0;
				state.filterTsTo = 0;
			}
			if (patch.ts_from !== undefined || patch.ts_to !== undefined) {
				state.filterTsFrom = Number(patch.ts_from || 0);
				state.filterTsTo = Number(patch.ts_to || 0);
				state.filterWin = 0;
			}
			state.pageOffset = 0;
			if (switchToLogs)
				state.tab = 'logs';
			hideTip();
			renderTabBar();
			renderFilterBar();
			renderTabBody();
			fetchEvents();
		}

		function exportCsv() {
			if (state.exporting)
				return;
			state.exporting = true;
			renderTabBody();

			var collected = [];
			var chunk = 200;
			var gMeta = (state.status && state.status.group_meta) || {};

			function nextPage(off) {
				return callAuditEvents(
					state.filterQ,
					state.filterDev,
					Number(state.filterGrp || 0),
					state.filterSrc,
					Number(state.filterWin || 0),
					chunk,
					off,
					Number(state.filterTsFrom || 0),
					Number(state.filterTsTo || 0)
				).then(function(res) {
					var list = (res && res.items) || [];
					for (var i = 0; i < list.length; i++)
						collected.push(list[i]);
					var total = Number((res && res.total) || 0);
					var ramMax = Number((state.status && state.status.ram_spool && state.status.ram_spool.ram_max_entries) || 4096);
					var exportCap = Math.min(65536, Math.max(4096, ramMax));
					if (list.length === chunk && off + chunk < total && collected.length < exportCap)
						return nextPage(off + chunk);
					return collected;
				});
			}

			nextPage(0).then(function(rows) {
				state.exporting = false;
				var header = [
					'Seq', 'Timestamp', 'LAN Device', 'LAN IP', 'LAN MAC',
					'Proto', 'Remote IP', 'Remote Port', 'Source',
					'Meter Group', 'App Name', 'App ID', 'Domain / SNI', 'Queue', 'Initial Bytes'
				].map(csvCell).join(',');
				var lines = [header];
				rows.forEach(function(e) {
					var dev = resolveDevice(e.mac, e.src, hints, devNamesMap());
					lines.push([
						e.seq,
						formatIsoTime(e.ts),
						dev.name || dev.ip || e.src,
						dev.ip || e.src,
						dev.mac,
						e.proto === 17 ? 'UDP' : 'TCP',
						e.dst,
						e.dport,
						auditSourceLabel(e.source),
						groupDisplayName(e.audit_grp, gMeta, ''),
						e.app_name || '',
						e.app_id || '',
						e.host || '',
						e.cos >= 0 ? ('Q' + e.cos) : '',
						e.bytes || 0
					].map(csvCell).join(','));
				});
				var bom = '\uFEFF';
				var blob = new Blob([bom + lines.join('\r\n') + '\r\n'], { type: 'text/csv;charset=utf-8' });
				var url = URL.createObjectURL(blob);
				var now = new Date();
				var pad = function(n) { return n < 10 ? ('0' + n) : String(n); };
				var fname = 'airoha-audit-' + now.getFullYear() + pad(now.getMonth() + 1) + pad(now.getDate()) + '-' +
					pad(now.getHours()) + pad(now.getMinutes()) + pad(now.getSeconds()) + '.csv';
				var a = E('a', { href: url, download: fname });
				a.click();
				window.setTimeout(function() { URL.revokeObjectURL(url); }, 1000);
				ui.addNotification(null, E('p', {}, [_('Exported %d behavior audit events to CSV.').format(rows.length)]), 'info');
				renderTabBody();
			}).catch(function(err) {
				state.exporting = false;
				ui.addNotification(null, E('p', {}, [_('CSV export failed: %s').format(err && err.message ? err.message : String(err))]), 'error');
				renderTabBody();
			});
		}

		function renderFilterBar() {
			if (!hasActiveFilters()) {
				dom.content(filterBarMount, []);
				return;
			}
			var gMeta = (state.status && state.status.group_meta) || {};
			var chips = [];
			if (state.filterDev) {
				var dInfo = resolveDevice(state.filterDev, state.filterDev, hints, devNamesMap());
				chips.push(E('button', {
					type: 'button',
					class: 'aq-viz-chip',
					click: function() { applyVisualFilter({ device: '' }, false); }
				}, [_('Device: %s ×').format(dInfo.name || dInfo.ip || state.filterDev)]));
			}
			if (state.filterGrp > 0) {
				chips.push(E('button', {
					type: 'button',
					class: 'aq-viz-chip',
					click: function() { applyVisualFilter({ grp: 0 }, false); }
				}, [_('Group: %s ×').format(groupDisplayName(state.filterGrp, gMeta, ''))]));
			}
			if (state.filterSrc) {
				chips.push(E('button', {
					type: 'button',
					class: 'aq-viz-chip',
					click: function() { applyVisualFilter({ source: '' }, false); }
				}, [_('Engine: %s ×').format(auditSourceLabel(state.filterSrc))]));
			}
			if (state.filterQ) {
				chips.push(E('button', {
					type: 'button',
					class: 'aq-viz-chip',
					click: function() { applyVisualFilter({ q: '' }, false); }
				}, [_('Keyword: %s ×').format(state.filterQ)]));
			}
			if (state.filterTsFrom > 0 && state.filterTsTo > 0) {
				chips.push(E('button', {
					type: 'button',
					class: 'aq-viz-chip',
					click: function() { applyVisualFilter({ ts_from: 0, ts_to: 0 }, false); }
				}, [_('Slice: %s–%s ×').format(formatShortTime(state.filterTsFrom), formatShortTime(state.filterTsTo))]));
			}

			dom.content(filterBarMount, [
				E('div', { class: 'aq-viz-filterbar' }, [
					E('strong', {}, [_('Active Visual Filter:')])
				].concat(chips).concat([
					E('span', { style: 'margin-left:auto;display:inline-flex;gap:6px;flex-wrap:wrap' }, [
						state.tab !== 'logs' ? E('button', {
							type: 'button',
							class: 'btn cbi-button cbi-button-apply aq-btn-sm',
							click: function() { state.tab = 'logs'; renderTabBar(); renderTabBody(); fetchEvents(); }
						}, [_('Open Full Log (%d) ▸').format(state.eventsTotal)]) : null,
						E('button', {
							type: 'button',
							class: 'btn cbi-button aq-btn-sm',
							click: function() { applyVisualFilter({ reset: true }, false); }
						}, [_('Clear All')])
					])
				]))
			]);
		}

		function renderKpis() {
			var st = state.status || {};
			var mib = st.audit_mib || {};
			var dpi = st.dpi || {};
			var ppe = st.ppe || {};
			var rs = st.ring_summary || { total_in_ring: 0, unique_devices: 0, unique_hosts: 0, sources: {} };
			var sto = st.storage || { has_usb_host: false, mounts: [], active_mode: 'ram' };

			var dpiAvail = !!dpi.available;
			var mibTone = !dpiAvail ? 'warn' : (!mib.available ? 'danger' : (!mib.enabled ? 'warn' : (mib.hw_acnt ? 'good' : 'warn')));
			var mibBadge = !dpiAvail ? _('Hardware Only (No DPI)') : (!mib.available ? _('Kernel Offline') : (!mib.enabled ? _('Paused') : (mib.hw_acnt ? _('QDMA HW Accounting') : _('DPI Meter (Pre-Offload)'))));
			var k1 = qos.card(_('Group Meter Total Traffic'), qos.badge(mibBadge, mibTone), [
				E('div', { class: 'aq-kpi' }, [qos.formatBytes(mib.total_bytes || 0)]),
				E('p', { class: 'aq-note' }, [
					_('Live: ↑ %s · ↓ %s').format(qos.formatBps(state.totalUlBps), qos.formatBps(state.totalDlBps))
				]),
				E('p', { class: 'aq-note' }, [
					_('Cumulative: ↑ %s · ↓ %s · %d pkts').format(
						qos.formatBytes(mib.total_ul_bytes || 0),
						qos.formatBytes(mib.total_dl_bytes || 0),
						mib.total_pkts || 0
					)
				]),
				(mib.rate_limited_groups || mib.rate_limited) > 0 ? E('p', { class: 'aq-note', style: 'color:var(--aq-warn);font-weight:500' }, [
					_('HW limits: %d groups (%d dropped pkts)').format(mib.rate_limited_groups || mib.rate_limited || 0, mib.total_drop_pkts || 0)
				]) : null
			]);

			var ppeEntries = (ppe && ppe.entries) || 0;
			var dpiTracked = (dpi && dpi.flows_tracked) || 0;
			var dpiClassified = (dpi && dpi.flows_classified) || 0;
			var k2 = qos.card(_('PPE2 & Tracked DPI Flows'), qos.badge((ppeEntries > 0 || dpiTracked > 0) ? _('Active') : _('Standby'), (ppeEntries > 0 || dpiTracked > 0) ? 'good' : ''), [
				E('div', { class: 'aq-kpi' }, [_('%d PPE2 · %d DPI').format(ppeEntries, dpiTracked)]),
				qos.meterBar(dpiClassified, Math.max(1, dpiTracked), true),
				E('p', { class: 'aq-note' }, [
					_('DPI classified: %d / %d tracked flows · Works even when QoS shaping is paused.').format(dpiClassified, dpiTracked)
				])
			]);

			var ringCnt = dpi.audit_ring_count != null ? dpi.audit_ring_count : (rs.total_in_ring || 0);
			var ringCap = dpi.audit_ring_cap || 4096;
			var ramSp = st.ram_spool || null;
			var effCnt = (ramSp && ramSp.buffered_events > ringCnt) ? ramSp.buffered_events : ringCnt;
			var effCap = (ramSp && ramSp.ram_max_entries > ringCap) ? ramSp.ram_max_entries : ringCap;
			var srcs = rs.sources || {};
			var k3 = qos.card(_('Behavior Audit Events'), qos.badge(!dpiAvail ? _('Unavailable') : (dpi.audit_enabled ? _('Capturing') : _('Paused')), !dpiAvail ? 'warn' : (dpi.audit_enabled ? 'good' : 'warn')), [
				E('div', { class: 'aq-kpi' }, [
					effCap > 4096
						? _('%d / %d in RAM').format(effCnt, effCap)
						: _('%d / %d in ring').format(ringCnt, ringCap)
				]),
				E('p', { class: 'aq-note' }, [
					_('Total captured: %d · %d devices · %d unique domains').format(
						dpi.audit_events || 0, rs.unique_devices || 0, rs.unique_hosts || 0
					)
				]),
				E('p', { class: 'aq-note' }, [
					_('TLS SNI %d · QUIC %d · HTTP %d · DNS %d').format(
						(srcs.tls_sni || 0) + (srcs.audit_sni || 0),
						srcs.quic_sni || 0,
						srcs.http_host || 0,
						srcs.audit_dns || 0
					)
				])
			]);

			var stoBadgeText = sto.active_mode === 'usb'
				? _('USB Disk Active')
				: (sto.has_usb_host ? _('RAM Only · USB Ready') : _('RAM Only (No USB)'));
			var stoBadgeTone = sto.active_mode === 'usb' ? 'good' : 'info';
			var usbInfo = sto.usb_stats;
			var k4 = qos.card(_('Adaptive Log Storage'), qos.badge(stoBadgeText, stoBadgeTone), [
				E('div', { class: 'aq-kpi' }, [
					sto.active_mode === 'usb' ? _('USB JSONL + RAM') : _('RAM Ring Only')
				]),
				E('p', { class: 'aq-note' }, [
					sto.active_mode === 'usb'
						? _('Path: %s · %d daily files (%s)').format(
							(usbInfo && usbInfo.dir) || (sto.active_usb_path + '/airoha-audit'),
							(usbInfo && usbInfo.files) || 0,
							qos.formatBytes((usbInfo && usbInfo.total_bytes) || 0)
						)
						: (sto.has_usb_host
							? _('USB controller detected (%d writable mounts). Enable USB persistence below or export CSV anytime.').format((sto.mounts || []).length)
							: _('Hardware model has no USB port — locked to RAM ring (~600 KiB, zero internal flash wear).'))
				])
			]);

			var noDpiBanner = !dpiAvail ? E('div', { class: 'aq-cat-result is-error', style: 'margin-bottom:14px' }, [
				E('strong', {}, [_('Pure Hardware QoS Mode (No Kernel DPI): ')]),
				_('kmod-airoha-dpi is not installed or loaded. App/domain rate limiting, DPI blocking, and behavior auditing are disabled; PPE2/QDMA 8-VoQ queues, Port Shaper, and Netfilter DoS remain active.')
			]) : null;
			dom.content(kpiMount, [
				noDpiBanner,
				E('div', { class: 'aq-grid' }, [k1, k2, k3, k4])
			]);
		}

		function renderTabBar() {
			var st = state.status || {};
			var activeGrps = ((st.audit_mib && st.audit_mib.groups) || []).filter(function(g) { return g.total_bytes > 0 || g.total_pkts > 0; }).length;
			var ringCnt = (st.dpi && st.dpi.audit_ring_count != null) ? st.dpi.audit_ring_count : ((st.ring_summary && st.ring_summary.total_in_ring) || 0);
			var devCnt = (st.devices || []).length;

			var tabs = [
				{ id: 'visual', label: _('Visual Audit Studio') },
				{ id: 'ranking', label: _('Group Traffic Ranking (%d)').format(activeGrps) },
				{ id: 'logs', label: _('Behavior Audit Log (%d)').format(ringCnt) },
				{ id: 'devices', label: _('Per-Device Profiles (%d)').format(devCnt) }
			];

			dom.content(tabBarMount, [
				E('div', { class: 'aq-audit-tabs' }, tabs.map(function(t) {
					return E('button', {
						type: 'button',
						class: 'aq-audit-tab' + (state.tab === t.id ? ' is-active' : ''),
						click: function() {
							state.tab = t.id;
							hideTip();
							renderTabBar();
							renderFilterBar();
							renderTabBody();
							if (t.id === 'logs' || (t.id === 'visual' && hasActiveFilters()))
								fetchEvents();
						}
					}, [t.label]);
				}))
			]);
		}

		/* --- Chart 1: Live Group Dual-Area Throughput Chart --- */
		function buildThroughputCard() {
			var st = state.status || {};
			var gMeta = st.group_meta || {};
			var hist = state.history;
			var W = 780, H = 206, padL = 72, padR = 14, padT = 12, padB = 22;
			var plotW = W - padL - padR;
			var plotH = H - padT - padB;

			var peakDl = 0, peakUl = 0;
			hist.forEach(function(p) {
				if (p.dlBps > peakDl) peakDl = p.dlBps;
				if (p.ulBps > peakUl) peakUl = p.ulBps;
			});
			var maxY = Math.max(100000, peakDl, peakUl) * 1.15;

			var colDl = 'var(--v-chart-1, #059669)';
			var colUl = 'var(--v-chart-2, #2e63ff)';
			var defs = svgEl('defs', {}, [
				svgEl('linearGradient', { id: 'aqGradDl', x1: '0', y1: '0', x2: '0', y2: '1' }, [
					svgEl('stop', { offset: '0%', 'stop-color': colDl, 'stop-opacity': '0.18' }),
					svgEl('stop', { offset: '100%', 'stop-color': colDl, 'stop-opacity': '0.01' })
				]),
				svgEl('linearGradient', { id: 'aqGradUl', x1: '0', y1: '0', x2: '0', y2: '1' }, [
					svgEl('stop', { offset: '0%', 'stop-color': colUl, 'stop-opacity': '0.16' }),
					svgEl('stop', { offset: '100%', 'stop-color': colUl, 'stop-opacity': '0.01' })
				])
			]);

			var nodes = [defs];
			for (var gi = 0; gi <= 3; gi++) {
				var gy = padT + (plotH * gi) / 3;
				var yVal = maxY * (1 - gi / 3);
				nodes.push(svgEl('line', {
					x1: padL, y1: gy.toFixed(1), x2: W - padR, y2: gy.toFixed(1),
					stroke: 'var(--aq-grid-line)', 'stroke-dasharray': gi === 3 ? null : '3 3', 'stroke-width': '1'
				}));
				nodes.push(svgEl('text', {
					x: padL - 7, y: (gy + 4).toFixed(1), 'text-anchor': 'end',
					fill: 'var(--aq-muted)', 'font-size': '12'
				}, [qos.formatBps(yVal)]));
			}

			var crossLine = svgEl('line', {
				x1: 0, y1: padT, x2: 0, y2: padT + plotH,
				stroke: 'var(--aq-accent)', 'stroke-width': '1', 'stroke-dasharray': '3 2', visibility: 'hidden'
			});
			var dotDl = svgEl('circle', { r: '4', fill: colDl, stroke: 'var(--aq-surface)', 'stroke-width': '1.5', visibility: 'hidden' });
			var dotUl = svgEl('circle', { r: '4', fill: colUl, stroke: 'var(--aq-surface)', 'stroke-width': '1.5', visibility: 'hidden' });

			if (hist.length >= 2) {
				var ptsDl = [], ptsUl = [];
				var n = hist.length;
				for (var i = 0; i < n; i++) {
					var x = padL + (plotW * i) / Math.max(1, n - 1);
					var yDl = padT + plotH - Math.min(1, hist[i].dlBps / maxY) * plotH;
					var yUl = padT + plotH - Math.min(1, hist[i].ulBps / maxY) * plotH;
					ptsDl.push([x, yDl]);
					ptsUl.push([x, yUl]);
				}
				var lineD = function(pts) {
					if (pts.length < 2) return '';
					var d = 'M' + pts[0][0].toFixed(1) + ',' + pts[0][1].toFixed(1);
					for (var k = 0; k < pts.length - 1; k++) {
						var p0 = pts[k], p1 = pts[k + 1];
						var mx = ((p0[0] + p1[0]) / 2).toFixed(1);
						d += ' C' + mx + ',' + p0[1].toFixed(1) + ' ' + mx + ',' + p1[1].toFixed(1) + ' ' + p1[0].toFixed(1) + ',' + p1[1].toFixed(1);
					}
					return d;
				};
				var areaD = function(pts) {
					var base = (padT + plotH).toFixed(1);
					return lineD(pts) + ' L' + pts[pts.length - 1][0].toFixed(1) + ',' + base + ' L' + pts[0][0].toFixed(1) + ',' + base + ' Z';
				};
				nodes.push(svgEl('path', { d: areaD(ptsDl), fill: 'url(#aqGradDl)' }));
				nodes.push(svgEl('path', { d: areaD(ptsUl), fill: 'url(#aqGradUl)' }));
				nodes.push(svgEl('path', { d: lineD(ptsDl), fill: 'none', stroke: colDl, 'stroke-width': '2', 'stroke-linejoin': 'round' }));
				nodes.push(svgEl('path', { d: lineD(ptsUl), fill: 'none', stroke: colUl, 'stroke-width': '2', 'stroke-linejoin': 'round' }));

				/* X-axis start/mid/end timestamps */
				[0, Math.floor((n - 1) / 2), n - 1].forEach(function(ti) {
					var tx = padL + (plotW * ti) / Math.max(1, n - 1);
					nodes.push(svgEl('text', {
						x: tx.toFixed(1), y: H - 4, 'text-anchor': ti === 0 ? 'start' : (ti === n - 1 ? 'end' : 'middle'),
						fill: 'var(--aq-muted)', 'font-size': '12'
					}, [formatShortTime(hist[ti].ts)]));
				});

				nodes.push(crossLine, dotDl, dotUl);

				/* Interactive invisible hover slices */
				var colW = plotW / Math.max(1, n - 1);
				for (var hi = 0; hi < n; hi++) {
					(function(idx) {
						var p = hist[idx];
						var px = ptsDl[idx][0];
						var rx = Math.max(padL, px - colW / 2);
						var rw = Math.min(W - padR - rx, colW);
						nodes.push(svgEl('rect', {
							x: rx.toFixed(1), y: padT, width: Math.max(6, rw).toFixed(1), height: plotH,
							fill: 'transparent', style: 'cursor:crosshair',
							mouseenter: function(ev) {
								crossLine.setAttribute('x1', px.toFixed(1));
								crossLine.setAttribute('x2', px.toFixed(1));
								crossLine.setAttribute('visibility', 'visible');
								dotDl.setAttribute('cx', px.toFixed(1));
								dotDl.setAttribute('cy', ptsDl[idx][1].toFixed(1));
								dotDl.setAttribute('visibility', 'visible');
								dotUl.setAttribute('cx', px.toFixed(1));
								dotUl.setAttribute('cy', ptsUl[idx][1].toFixed(1));
								dotUl.setAttribute('visibility', 'visible');
								var lines = [
									_('↓ Download: %s').format(qos.formatBps(p.dlBps)),
									_('↑ Upload: %s').format(qos.formatBps(p.ulBps))
								];
								if (p.topGrp > 0 && p.topBps > 0)
									lines.push(_('Top active: %s (%s)').format(groupDisplayName(p.topGrp, gMeta, ''), qos.formatBps(p.topBps)));
								showTip(ev, formatShortTime(p.ts), lines);
							},
							mousemove: function(ev) {
								var lines = [
									_('↓ Download: %s').format(qos.formatBps(p.dlBps)),
									_('↑ Upload: %s').format(qos.formatBps(p.ulBps))
								];
								if (p.topGrp > 0 && p.topBps > 0)
									lines.push(_('Top active: %s (%s)').format(groupDisplayName(p.topGrp, gMeta, ''), qos.formatBps(p.topBps)));
								showTip(ev, formatShortTime(p.ts), lines);
							},
							mouseleave: function() {
								crossLine.setAttribute('visibility', 'hidden');
								dotDl.setAttribute('visibility', 'hidden');
								dotUl.setAttribute('visibility', 'hidden');
								hideTip();
							}
						}));
					})(hi);
				}
			} else {
				nodes.push(svgEl('text', {
					x: (padL + plotW / 2).toFixed(1), y: (padT + plotH / 2).toFixed(1),
					'text-anchor': 'middle', fill: 'var(--aq-muted)', 'font-size': '12'
				}, [_('Sampling live group meter throughput (next tick in 4s)…')]));
			}

			var svg = svgEl('svg', {
				class: 'aq-viz-svg aq-viz-svg-spark',
				viewBox: '0 0 ' + W + ' ' + H,
				width: String(W),
				height: String(H),
				preserveAspectRatio: 'xMidYMid meet'
			}, nodes);

			/* Live speed tickers by active group */
			var activeTickers = Object.keys(state.rates).map(function(k) {
				var r = state.rates[k];
				return { grp: Number(k), ul: r.ul || 0, dl: r.dl || 0, tot: (r.ul || 0) + (r.dl || 0) };
			}).filter(function(x) { return x.tot > 0; }).sort(function(a, b) { return b.tot - a.tot; }).slice(0, 4);

			var tickerRow = activeTickers.length
				? E('div', { class: 'aq-viz-ticker-row' }, [
					E('span', { class: 'aq-note aq-viz-ticker-lbl' }, [_('Active now:')]),
					E('div', { class: 'aq-viz-ticker-list' }, activeTickers.map(function(tk) {
						return E('button', {
							type: 'button',
							class: 'aq-viz-ticker',
							click: function() { applyVisualFilter({ grp: tk.grp }, false); }
						}, [
							E('strong', {}, [groupDisplayName(tk.grp, gMeta, '')]),
							E('span', { class: 'aq-mono', style: 'color:var(--aq-good)' }, ['↓' + qos.formatBps(tk.dl)]),
							E('span', { class: 'aq-mono', style: 'color:var(--aq-accent)' }, ['↑' + qos.formatBps(tk.ul)])
						]);
					}))
				])
				: null;

			return qos.card(
				_('Live Group Meter Throughput Curve'),
				qos.badge(_('Peak ↓ %s').format(qos.formatBps(peakDl)), peakDl > 0 ? 'good' : ''),
				[
					E('div', { class: 'aq-viz-inner aq-viz-spark-body' }, [
						E('div', { class: 'aq-viz-spark-meta' }, [
							E('span', { style: 'display:inline-flex;align-items:center;gap:5px' }, [
								E('span', { class: 'aq-viz-dot', style: 'background:' + colDl }),
								E('strong', {}, [_('Download: %s').format(qos.formatBps(state.totalDlBps))])
							]),
							E('span', { style: 'display:inline-flex;align-items:center;gap:5px' }, [
								E('span', { class: 'aq-viz-dot', style: 'background:' + colUl }),
								E('strong', {}, [_('Upload: %s').format(qos.formatBps(state.totalUlBps))])
							]),
							E('span', { class: 'aq-note', style: 'margin:0 0 0 auto' }, [_('Hover curve for exact sample')])
						]),
						svg,
						tickerRow
					])
				]
			);
		}

		/* --- Chart 2: Interactive Group Traffic Composition Donut Chart --- */
		function buildDonutCard() {
			var st = state.status || {};
			var mib = st.audit_mib || { groups: [], total_bytes: 0 };
			var gMeta = st.group_meta || {};
			var nonZero = (mib.groups || []).filter(function(g) { return Number(g.total_bytes || 0) > 0; });
			var total = Number(mib.total_bytes || 0);

			if (!nonZero.length || total <= 0) {
				return qos.card(_('Group Traffic Breakdown'), qos.badge(_('Waiting'), ''), [
					E('p', { class: 'aq-note' }, [_('No group meter traffic recorded yet. Once connections are classified by kmod-airoha-dpi, interactive category slices will appear here.')])
				]);
			}

			var slices = [];
			var topN = nonZero.slice(0, 6);
			var restUl = 0, restDl = 0, restTot = 0;
			for (var ri = 6; ri < nonZero.length; ri++) {
				restUl += Number(nonZero[ri].ul_bytes || 0);
				restDl += Number(nonZero[ri].dl_bytes || 0);
				restTot += Number(nonZero[ri].total_bytes || 0);
			}
			topN.forEach(function(g, idx) {
				slices.push({
					grp: g.grp,
					name: groupDisplayName(g.grp, gMeta, g.label),
					ul: Number(g.ul_bytes || 0),
					dl: Number(g.dl_bytes || 0),
					total: Number(g.total_bytes || 0),
					pct: (Number(g.total_bytes || 0) / total) * 100,
					color: VIZ_COLORS[idx % VIZ_COLORS.length]
				});
			});
			if (restTot > 0) {
				slices.push({
					grp: 0,
					name: _('Other Groups (%d)').format(nonZero.length - 6),
					ul: restUl, dl: restDl, total: restTot,
					pct: (restTot / total) * 100,
					color: '#94a3b8'
				});
			}

			var cx = 100, cy = 100, r = 68, circ = 2 * Math.PI * r;
			var centerTitle = svgEl('text', {
				x: cx, y: cy - 10, 'text-anchor': 'middle',
				fill: 'var(--aq-muted)', 'font-size': '11'
			}, [_('Total Meter')]);
			var centerVal = svgEl('text', {
				x: cx, y: cy + 12, 'text-anchor': 'middle',
				fill: 'var(--aq-text)', 'font-size': '16', 'font-weight': '700'
			}, [qos.formatBytes(total)]);
			var centerSub = svgEl('text', {
				x: cx, y: cy + 28, 'text-anchor': 'middle',
				fill: 'var(--aq-muted)', 'font-size': '10'
			}, [_('%d active groups').format(nonZero.length)]);

			var arcEls = [];
			var legEls = [];
			var offset = 0;

			function setHighlight(idx) {
				arcEls.forEach(function(a, i) {
					a.setAttribute('class', 'aq-viz-slice' + (idx < 0 ? '' : (i === idx ? ' is-hi' : ' is-dim')));
				});
				legEls.forEach(function(l, i) {
					var isAct = (idx === i) || (idx < 0 && state.filterGrp > 0 && slices[i].grp === state.filterGrp);
					l.className = 'aq-viz-leg-item' + (isAct ? ' is-active' : '');
				});
				if (idx >= 0 && slices[idx]) {
					var sl = slices[idx];
					centerTitle.textContent = truncLabel(sl.name, 12);
					centerVal.textContent = qos.formatBytes(sl.total);
					centerSub.textContent = sl.pct.toFixed(1) + '%';
				} else {
					centerTitle.textContent = _('Total Meter');
					centerVal.textContent = qos.formatBytes(total);
					centerSub.textContent = _('%d active groups').format(nonZero.length);
				}
			}

			var ringNodes = [];

			slices.forEach(function(sl, idx) {
				var frac = sl.total / total;
				var segLen = Math.max(2, frac * circ);
				var dash = segLen.toFixed(2) + ' ' + Math.max(0, circ - segLen).toFixed(2);
				var dashOff = (-offset).toFixed(2);
				offset += frac * circ;

				var onClick = function() {
					if (sl.grp > 0)
						applyVisualFilter({ grp: state.filterGrp === sl.grp ? 0 : sl.grp }, false);
				};
				var onHover = function(ev) {
					setHighlight(idx);
					showTip(ev, sl.name + ' (' + sl.pct.toFixed(1) + '%)', [
						_('Total: %s').format(qos.formatBytes(sl.total)),
						_('↑ UL: %s · ↓ DL: %s').format(qos.formatBytes(sl.ul), qos.formatBytes(sl.dl)),
						sl.grp > 0 ? _('Click to filter events in Group #%d').format(sl.grp) : ''
					].filter(Boolean));
				};
				var onLeave = function() {
					setHighlight(-1);
					hideTip();
				};

				var arc = svgEl('circle', {
					class: 'aq-viz-slice',
					cx: cx, cy: cy, r: r, fill: 'none',
					stroke: sl.color, 'stroke-width': '22',
					'stroke-dasharray': dash,
					'stroke-dashoffset': dashOff,
					mouseenter: onHover,
					mousemove: onHover,
					mouseleave: onLeave,
					click: onClick
				});
				arcEls.push(arc);
				ringNodes.push(arc);

				var leg = E('div', {
					class: 'aq-viz-leg-item' + (state.filterGrp > 0 && sl.grp === state.filterGrp ? ' is-active' : ''),
					mouseenter: onHover,
					mouseleave: onLeave,
					click: onClick
				}, [
					E('span', { class: 'aq-viz-dot', style: 'background:' + sl.color }),
					E('div', { style: 'min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap' }, [
						E('strong', {}, [sl.name]),
						E('div', { class: 'aq-note aq-mono', style: 'margin:0;font-size:10.5px' }, [
							'↑' + qos.formatBytes(sl.ul) + ' ↓' + qos.formatBytes(sl.dl)
						])
					]),
					E('div', { class: 'aq-mono', style: 'text-align:right;font-weight:600' }, [
						qos.formatBytes(sl.total),
						E('div', { class: 'aq-note', style: 'margin:0;font-size:10.5px' }, [sl.pct.toFixed(1) + '%'])
					])
				]);
				legEls.push(leg);
			});

			var svgNodes = [
				svgEl('circle', { cx: cx, cy: cy, r: r, fill: 'none', stroke: 'var(--aq-inset)', 'stroke-width': '22' }),
				svgEl('g', { transform: 'rotate(-90 100 100)' }, ringNodes),
				centerTitle, centerVal, centerSub
			];
			var donutSvg = svgEl('svg', { class: 'aq-viz-svg aq-viz-svg-donut', viewBox: '0 0 200 200', width: '176', height: '176' }, svgNodes);

			return qos.card(
				_('Group Traffic Breakdown'),
				qos.badge(_('Click Slice to Filter'), 'info'),
				[
					E('div', { class: 'aq-viz-donut-layout' }, [
						donutSvg,
						E('div', { class: 'aq-viz-legend' }, legEls)
					])
				]
			);
		}

		/* --- Chart 3: Interactive Device <-> App/Category Flow Sankey Diagram --- */
		function buildSankeyCard() {
			var st = state.status || {};
			var gMeta = st.group_meta || {};
			var fm = (st.visual && st.visual.flow_matrix) || { devices: [], targets: [], links: [] };
			var devs = fm.devices || [];
			var tgts = fm.targets || [];
			var links = fm.links || [];

			if (!devs.length || !tgts.length || !links.length) {
				return qos.card(_('Device ↔ App Behavior Flow Map'), qos.badge(_('No Flows Yet'), ''), [
					E('p', { class: 'aq-note' }, [_('No LAN device-to-app behavior events captured in the ring buffer yet.')])
				]);
			}

			var W = 780, H = 292;
			var leftX = 176, rightX = 588, nodeW = 13;
			var topY = 10, botY = H - 10, usableH = botY - topY, gap = 9;

			function layoutCol(items) {
				var tot = 0;
				items.forEach(function(it) { tot += Math.max(1, Number(it.count || 1)); });
				var availH = Math.max(40, usableH - gap * Math.max(0, items.length - 1));
				var y = topY;
				return items.map(function(it, i) {
					var h = Math.max(12, (Math.max(1, Number(it.count || 1)) / Math.max(1, tot)) * availH);
					var box = { y: y, h: h, off: 0, color: VIZ_COLORS[i % VIZ_COLORS.length] };
					y += h + gap;
					return box;
				});
			}

			var devBoxes = layoutCol(devs);
			var tgtBoxes = layoutCol(tgts);

			/* Normalize column overflow if min-heights exceeded usableH */
			[devBoxes, tgtBoxes].forEach(function(col) {
				var last = col[col.length - 1];
				if (last && last.y + last.h > botY) {
					var scale = usableH / ((last.y + last.h) - topY);
					col.forEach(function(b) {
						b.y = topY + (b.y - topY) * scale;
						b.h = Math.max(8, b.h * scale);
					});
				}
			});

			/* Compute sum of connected link weights per node so ribbons fill node heights cleanly */
			var devLinkSum = devs.map(function() { return 0; });
			var tgtLinkSum = tgts.map(function() { return 0; });
			links.forEach(function(lk) {
				devLinkSum[lk.src] = (devLinkSum[lk.src] || 0) + lk.count;
				tgtLinkSum[lk.dst] = (tgtLinkSum[lk.dst] || 0) + lk.count;
			});

			var linkEls = [];
			var devNodeEls = [];
			var tgtNodeEls = [];

			function highlightSankey(kind, idx) {
				if (kind === 'none') {
					linkEls.forEach(function(o) { o.el.setAttribute('class', 'aq-viz-sankey-link'); });
					devNodeEls.forEach(function(el) { el.setAttribute('class', 'aq-viz-sankey-node'); });
					tgtNodeEls.forEach(function(el) { el.setAttribute('class', 'aq-viz-sankey-node'); });
					return;
				}
				var activeDevs = {}, activeTgts = {};
				linkEls.forEach(function(o, li) {
					var match = (kind === 'dev' && o.lk.src === idx) ||
						(kind === 'tgt' && o.lk.dst === idx) ||
						(kind === 'link' && li === idx);
					o.el.setAttribute('class', 'aq-viz-sankey-link ' + (match ? 'is-hi' : 'is-dim'));
					if (match) {
						activeDevs[o.lk.src] = true;
						activeTgts[o.lk.dst] = true;
					}
				});
				devNodeEls.forEach(function(el, i) {
					el.setAttribute('class', 'aq-viz-sankey-node' + (activeDevs[i] ? '' : ' is-dim'));
				});
				tgtNodeEls.forEach(function(el, i) {
					el.setAttribute('class', 'aq-viz-sankey-node' + (activeTgts[i] ? '' : ' is-dim'));
				});
			}

			var svgNodes = [];
			var x1 = leftX + nodeW;
			var x2 = rightX;
			var midX = (x1 + x2) / 2;

			/* 1. Ribbons */
			links.forEach(function(lk, li) {
				var db = devBoxes[lk.src];
				var tb = tgtBoxes[lk.dst];
				if (!db || !tb) return;
				var sh = Math.max(2, (lk.count / Math.max(1, devLinkSum[lk.src])) * db.h);
				var th = Math.max(2, (lk.count / Math.max(1, tgtLinkSum[lk.dst])) * tb.h);
				var y1a = db.y + db.off;
				var y1b = Math.min(db.y + db.h, y1a + sh);
				db.off += sh;
				var y2a = tb.y + tb.off;
				var y2b = Math.min(tb.y + tb.h, y2a + th);
				tb.off += th;

				var dPath = [
					'M', x1.toFixed(1), y1a.toFixed(1),
					'C', midX.toFixed(1), y1a.toFixed(1), midX.toFixed(1), y2a.toFixed(1), x2.toFixed(1), y2a.toFixed(1),
					'L', x2.toFixed(1), y2b.toFixed(1),
					'C', midX.toFixed(1), y2b.toFixed(1), midX.toFixed(1), y1b.toFixed(1), x1.toFixed(1), y1b.toFixed(1),
					'Z'
				].join(' ');

				var devInfo = resolveDevice(devs[lk.src].mac, devs[lk.src].ip, hints, devNamesMap(), devs[lk.src]);
				var devLabel = devInfo.name || devInfo.ip || devs[lk.src].ip || devs[lk.src].mac;
				var tgt = tgts[lk.dst];
				var tgtLabel = tgt.is_app ? _(tgt.name) : groupDisplayName(tgt.grp, gMeta, '');

				var onHover = function(ev) {
					highlightSankey('link', li);
					showTip(ev, devLabel + ' → ' + tgtLabel, [
						_('%d audit events').format(lk.count),
						_('Click ribbon to filter this device + target')
					]);
				};
				var pathEl = svgEl('path', {
					class: 'aq-viz-sankey-link',
					d: dPath,
					fill: db.color,
					mouseenter: onHover,
					mousemove: onHover,
					mouseleave: function() { highlightSankey('none', -1); hideTip(); },
					click: function() {
						var patch = { device: devs[lk.src].mac || devs[lk.src].ip };
						if (tgt.is_app) patch.q = tgt.name;
						else patch.grp = tgt.grp;
						applyVisualFilter(patch, false);
					}
				});
				linkEls.push({ el: pathEl, lk: lk });
				svgNodes.push(pathEl);
			});

			/* 2. Left device nodes */
			devs.forEach(function(d, i) {
				var b = devBoxes[i];
				var info = resolveDevice(d.mac, d.ip, hints, devNamesMap(), d);
				var lbl = info.name || info.ip || d.ip || d.mac;
				var srcTxt = deviceSourceLabel(info.source);
				var onHover = function(ev) {
					highlightSankey('dev', i);
					var tipLines = [];
					if (info.ip || d.mac)
						tipLines.push((info.ip || d.ip || '') + (d.mac ? ((info.ip || d.ip ? ' · ' : '') + d.mac) : ''));
					if (srcTxt)
						tipLines.push(_('Source: %s').format(srcTxt));
					tipLines.push(_('%d audit events · Click to filter device').format(d.count));
					showTip(ev, lbl, tipLines);
				};
				var gEl = svgEl('g', {
					class: 'aq-viz-sankey-node',
					mouseenter: onHover,
					mousemove: onHover,
					mouseleave: function() { highlightSankey('none', -1); hideTip(); },
					click: function() {
						var key = d.mac || d.ip;
						applyVisualFilter({ device: state.filterDev === key ? '' : key }, false);
					}
				}, [
					svgEl('rect', { x: leftX, y: b.y.toFixed(1), width: nodeW, height: b.h.toFixed(1), rx: '3', fill: b.color }),
					svgEl('text', {
						x: leftX - 8, y: (b.y + b.h / 2 + 4).toFixed(1),
						'text-anchor': 'end', fill: 'var(--aq-text)', 'font-size': '12', 'font-weight': '600'
					}, [truncLabel(lbl, 16)])
				]);
				devNodeEls.push(gEl);
				svgNodes.push(gEl);
			});

			/* 3. Right target app/group nodes */
			tgts.forEach(function(t, i) {
				var b = tgtBoxes[i];
				var lbl = t.is_app ? _(t.name) : groupDisplayName(t.grp, gMeta, '');
				var onHover = function(ev) {
					highlightSankey('tgt', i);
					showTip(ev, lbl, [
						_('%d audit events · Click to filter').format(t.count)
					]);
				};
				var gEl = svgEl('g', {
					class: 'aq-viz-sankey-node',
					mouseenter: onHover,
					mousemove: onHover,
					mouseleave: function() { highlightSankey('none', -1); hideTip(); },
					click: function() {
						if (t.is_app)
							applyVisualFilter({ q: state.filterQ === t.name ? '' : t.name }, false);
						else
							applyVisualFilter({ grp: state.filterGrp === t.grp ? 0 : t.grp }, false);
					}
				}, [
					svgEl('rect', { x: rightX, y: b.y.toFixed(1), width: nodeW, height: b.h.toFixed(1), rx: '3', fill: b.color }),
					svgEl('text', {
						x: rightX + nodeW + 8, y: (b.y + b.h / 2 + 4).toFixed(1),
						'text-anchor': 'start', fill: 'var(--aq-text)', 'font-size': '12', 'font-weight': '500'
					}, [truncLabel(lbl, 18) + ' (' + t.count + ')'])
				]);
				tgtNodeEls.push(gEl);
				svgNodes.push(gEl);
			});

			return qos.card(
				_('Device ↔ App Behavior Flow Map'),
				qos.badge(_('Hover Highlight · Click Filter'), 'info'),
				[
					E('div', { class: 'aq-viz-inner' }, [
						svgEl('svg', {
							class: 'aq-viz-svg aq-viz-svg-sankey',
							viewBox: '0 0 ' + W + ' ' + H,
							width: String(W),
							height: String(H),
							preserveAspectRatio: 'xMidYMid meet'
						}, svgNodes)
					])
				]
			);
		}

		/* --- Chart 4: Interactive Activity Timeline + Protocol Mix + Top Domains --- */
		function buildTimelineAndDomainsCard() {
			var st = state.status || {};
			var vis = st.visual || {};
			var timeline = vis.timeline || [];
			var topDoms = (vis.top_domains || []).slice(0, 6);
			var srcs = (st.ring_summary && st.ring_summary.sources) || {};

			/* 4a. 24-bucket stacked SVG histogram */
			var W = 780, H = 94, padL = 36, padR = 10, padT = 8, padB = 18;
			var plotW = W - padL - padR, plotH = H - padT - padB;
			var maxB = 1;
			timeline.forEach(function(b) { if (b.total > maxB) maxB = b.total; });

			var hNodes = [
				svgEl('line', { x1: padL, y1: padT + plotH, x2: W - padR, y2: padT + plotH, stroke: 'var(--aq-grid-line)', 'stroke-width': '1' }),
				svgEl('text', { x: padL - 6, y: padT + 8, 'text-anchor': 'end', fill: 'var(--aq-muted)', 'font-size': '10.5' }, [String(maxB)]),
				svgEl('text', { x: padL - 6, y: padT + plotH, 'text-anchor': 'end', fill: 'var(--aq-muted)', 'font-size': '10.5' }, ['0'])
			];

			if (timeline.length) {
				var slotW = plotW / timeline.length;
				var barW = Math.max(5, slotW - 4);
				timeline.forEach(function(b, i) {
					var bx = padL + i * slotW + (slotW - barW) / 2;
					var totH = b.total > 0 ? Math.max(3, (b.total / maxB) * plotH) : 0;
					var appH = b.app > 0 ? Math.max(2, (b.app / maxB) * plotH) : 0;
					var genH = Math.max(0, totH - appH);
					var isSel = (state.filterTsFrom === b.start && state.filterTsTo === b.end);

					var onHover = function(ev) {
						showTip(ev, formatShortTime(b.start) + ' – ' + formatShortTime(b.end), [
							_('Total: %d events (%d matched apps)').format(b.total, b.app),
							_('TLS %d · QUIC %d · HTTP %d · DNS %d').format(b.tls, b.quic, b.http, b.dns),
							_('Click bar to filter this time window')
						]);
					};
					var gBar = svgEl('g', {
						class: 'aq-viz-histo-bar',
						mouseenter: onHover,
						mousemove: onHover,
						mouseleave: hideTip,
						click: function() {
							if (b.total <= 0) return;
							if (isSel) applyVisualFilter({ ts_from: 0, ts_to: 0 }, false);
							else applyVisualFilter({ ts_from: b.start, ts_to: b.end }, false);
						}
					}, [
						svgEl('rect', { x: bx.toFixed(1), y: padT, width: barW.toFixed(1), height: plotH, fill: isSel ? 'var(--aq-accent-soft)' : 'transparent', rx: '2' }),
						genH > 0 ? svgEl('rect', { x: bx.toFixed(1), y: (padT + plotH - totH).toFixed(1), width: barW.toFixed(1), height: genH.toFixed(1), rx: '2', fill: 'var(--v-chart-2, #2e63ff)', opacity: isSel ? '1' : '0.72' }) : null,
						appH > 0 ? svgEl('rect', { x: bx.toFixed(1), y: (padT + plotH - appH).toFixed(1), width: barW.toFixed(1), height: appH.toFixed(1), rx: '2', fill: 'var(--v-chart-1, #059669)' }) : null
					]);
					hNodes.push(gBar);
				});

				[0, Math.floor(timeline.length / 2), timeline.length - 1].forEach(function(ti) {
					var tx = padL + (ti + 0.5) * slotW;
					hNodes.push(svgEl('text', {
						x: tx.toFixed(1), y: H - 3,
						'text-anchor': ti === 0 ? 'start' : (ti === timeline.length - 1 ? 'end' : 'middle'),
						fill: 'var(--aq-muted)', 'font-size': '10'
					}, [formatShortTime(timeline[ti].start)]));
				});
			}

			var histoSvg = svgEl('svg', {
				class: 'aq-viz-svg aq-viz-svg-histo',
				viewBox: '0 0 ' + W + ' ' + H,
				width: String(W),
				height: String(H),
				preserveAspectRatio: 'xMidYMid meet'
			}, hNodes);

			/* 4b. Protocol / Engine Segmented Bar */
			var protoDefs = [
				{ k: 'tls_sni', label: _('TLS SNI'), cnt: Number(srcs.tls_sni || 0), color: 'var(--v-chart-1, #059669)' },
				{ k: 'quic_sni', label: _('QUIC SNI'), cnt: Number(srcs.quic_sni || 0), color: 'var(--v-chart-4, #11cdef)' },
				{ k: 'audit_sni', label: _('Audit SNI'), cnt: Number(srcs.audit_sni || 0), color: 'var(--v-chart-2, #2e63ff)' },
				{ k: 'http_host', label: _('HTTP Host'), cnt: Number(srcs.http_host || 0), color: 'var(--v-chart-3, #fb6340)' },
				{ k: 'audit_dns', label: _('DNS Query'), cnt: Number(srcs.audit_dns || 0), color: 'var(--v-chart-5, #8965e0)' }
			].filter(function(p) { return p.cnt > 0; });
			var protoSum = 0;
			protoDefs.forEach(function(p) { protoSum += p.cnt; });

			var protoBar = protoSum > 0 ? E('div', { class: 'aq-viz-proto-bar' }, protoDefs.map(function(p) {
				var pct = (p.cnt / protoSum) * 100;
				return E('div', {
					class: 'aq-viz-proto-seg',
					style: 'width:' + pct.toFixed(1) + '%;background:' + p.color,
					title: p.label + ': ' + p.cnt + ' (' + pct.toFixed(1) + '%)',
					click: function() { applyVisualFilter({ source: state.filterSrc === p.k ? '' : p.k }, false); }
				});
			})) : null;

			var protoPills = protoSum > 0 ? E('div', { class: 'aq-viz-proto-pills' }, protoDefs.map(function(p) {
				return E('button', {
					type: 'button',
					class: 'aq-btn-xs' + (state.filterSrc === p.k ? ' is-on' : ''),
					click: function() { applyVisualFilter({ source: state.filterSrc === p.k ? '' : p.k }, false); }
				}, [
					E('span', { class: 'aq-viz-dot', style: 'background:' + p.color + ';width:7px;height:7px;margin-right:4px' }),
					p.label + ' ' + p.cnt
				]);
			})) : null;

			/* 4c. Top Domains Horizontal Bar Chart */
			var maxDom = topDoms.length ? Math.max(1, topDoms[0].count) : 1;
			var domList = topDoms.length ? E('div', { class: 'aq-viz-dom-list' }, topDoms.map(function(d) {
				var pct = Math.min(100, (d.count / maxDom) * 100);
				return E('div', {
					class: 'aq-viz-dom-row',
					title: _('Click to filter domain %s').format(d.host),
					click: function() { applyVisualFilter({ q: state.filterQ === d.host ? '' : d.host }, false); }
				}, [
					E('div', { class: 'aq-mono', style: 'overflow:hidden;text-overflow:ellipsis;white-space:nowrap;color:var(--aq-text)' }, [
						d.host,
						d.app_name ? E('span', { class: 'aq-note', style: 'margin-left:5px' }, ['· ' + _(d.app_name)]) : null
					]),
					E('div', { class: 'aq-viz-dom-bar' }, [E('span', { style: 'width:' + pct.toFixed(1) + '%' })]),
					E('div', { class: 'aq-mono', style: 'text-align:right;color:var(--aq-muted);white-space:nowrap' }, [
						_('%d · %dd').format(d.count, d.devices || 1)
					])
				]);
			})) : E('p', { class: 'aq-note' }, [_('No visited domains captured yet.')]);

			return qos.card(
				_('Event Activity Timeline & Top Domains'),
				qos.badge(_('Click Bar or Domain'), 'info'),
				[
					E('div', { class: 'aq-viz-inner' }, [
						histoSvg,
						protoBar,
						protoPills,
						E('div', { style: 'font-size:11.5px;font-weight:600;color:var(--aq-muted);margin:2px 0 5px' }, [_('Top Accessed Domains / SNI (hits · devices):')]),
						domList
					])
				]
			);
		}

		function engineColor(src) {
			if (src === 'tls_sni' || src === 'oaf_bytes') return 'var(--v-chart-2, #2e63ff)';
			if (src === 'quic_sni') return 'var(--v-chart-4, #11cdef)';
			if (src === 'http_host') return 'var(--v-chart-1, #059669)';
			if (src === 'audit_sni' || src === 'audit_dns') return 'var(--v-chart-5, #8965e0)';
			return 'var(--v-chart-3, #fb6340)';
		}

		function formatDurationCompact(sec) {
			var s = Math.max(0, Math.round(Number(sec || 0)));
			if (s < 60) return s + 's';
			var m = Math.floor(s / 60);
			var rs = s % 60;
			if (m < 60) return rs > 0 ? (m + 'm' + rs + 's') : (m + 'm');
			var h = Math.floor(m / 60);
			var rm = m % 60;
			return rm > 0 ? (h + 'h' + rm + 'm') : (h + 'h');
		}

		function buildDeviceGanttChart(tl) {
			var buckets = (tl && tl.buckets) || [];
			var lanes = (tl && tl.lanes) || [];
			var minTs = Number((tl && tl.min_ts) || 0);
			var maxTs = Number((tl && tl.max_ts) || 0);
			var span = Math.max(60, maxTs - minTs);

			if (!buckets.length || !lanes.length) {
				return E('div', { class: 'aq-gantt-box' }, [
					E('p', { class: 'aq-note', style: 'margin:0' }, [_('No timeline data available for this device under the active filters.')])
				]);
			}

			var series = [
				{ k: 'matched', color: 'var(--v-chart-2, #2e63ff)', label: _('TLS App') },
				{ k: 'quic', color: 'var(--v-chart-4, #11cdef)', label: _('QUIC') },
				{ k: 'http', color: 'var(--v-chart-1, #059669)', label: _('HTTP') },
				{ k: 'sni_dns', color: 'var(--v-chart-5, #8965e0)', label: _('SNI / DNS') },
				{ k: 'bt_bulk', color: 'var(--v-chart-3, #fb6340)', label: _('BT / Bulk') }
			];

			var maxTot = 1;
			buckets.forEach(function(b) {
				if ((b.total || 0) > maxTot) maxTot = b.total;
			});

			/* 1. Compact 44px Activity Pulse strip (24 stacked CSS columns, click to zoom) */
			var pulseCols = buckets.map(function(b) {
				var tot = Number(b.total || 0);
				var segs = [];
				if (tot > 0) {
					series.slice().reverse().forEach(function(s) {
						var v = Number(b[s.k] || 0);
						if (v <= 0) return;
						var hPct = Math.max(4, (v / maxTot) * 100);
						segs.push(E('div', {
							class: 'aq-gantt-pseg',
							style: 'height:' + hPct.toFixed(1) + '%;background:' + s.color
						}));
					});
				}
				var tipLines = function() {
					var lns = [_('Total: %d events').format(tot)];
					series.forEach(function(s) {
						if (Number(b[s.k] || 0) > 0)
							lns.push(s.label + ': ' + b[s.k]);
					});
					if (b.top_label)
						lns.push(_('Top: %s (%d)').format(_(b.top_label), b.top_count || 0));
					if (tot > 0)
						lns.push(_('Click bar to zoom into this time slice'));
					return lns;
				};
				return E('div', {
					class: 'aq-gantt-pcol' + (tot > 0 ? ' is-hit' : ''),
					mouseenter: function(ev) { showTip(ev, formatClock(b.start_ts) + ' – ' + formatShortTime(b.end_ts), tipLines()); },
					mousemove: function(ev) { showTip(ev, formatClock(b.start_ts) + ' – ' + formatShortTime(b.end_ts), tipLines()); },
					mouseleave: hideTip,
					click: function() {
						if (tot > 0) {
							hideTip();
							applyVisualFilter({ ts_from: b.start_ts, ts_to: b.end_ts }, false);
						}
					}
				}, segs);
			});

			var pulseRow = E('div', { class: 'aq-gantt-row aq-gantt-pulse-row' }, [
				E('div', { style: 'font-size:11.5px;font-weight:600;color:var(--aq-muted)' }, [_('Activity Pulse')]),
				E('div', { class: 'aq-gantt-pulse' }, pulseCols),
				E('div', { class: 'aq-gantt-stat' }, [E('strong', {}, [String(tl.total || 0)]), ' ', _('hits')])
			]);

			/* 2. Shared Time Axis Ruler (5 crisp native-font clock ticks) */
			var tickNodes = [0, 0.25, 0.5, 0.75, 1].map(function(frac, idx) {
				var ts = Math.round(minTs + span * frac);
				var cls = 'aq-gantt-tick' + (idx === 0 ? ' is-first' : (idx === 4 ? ' is-last' : ''));
				var stAttr = (idx > 0 && idx < 4) ? ('left:' + (frac * 100) + '%') : null;
				return E('span', { class: cls, style: stAttr }, [formatClock(ts)]);
			});

			var rulerRow = E('div', { class: 'aq-gantt-row aq-gantt-ruler-row' }, [
				E('div', { style: 'font-weight:600' }, [_('App / Domain')]),
				E('div', { class: 'aq-gantt-ruler' }, tickNodes),
				E('div', { style: 'text-align:right;font-weight:600' }, [_('Hits / Span')])
			]);

			/* 3. Horizontal Application Activity Gantt Tracks (native 31px rows, never scales up on wide monitors) */
			var laneRows = lanes.map(function(lane, li) {
				var laneColor = lane.is_app ? VIZ_COLORS[li % VIZ_COLORS.length] : engineColor(lane.source);
				var dispLbl = lane.is_app ? _(lane.label) : (lane.is_host ? lane.label : auditSourceLabel(lane.label));
				var segs = lane.segments || [];

				var jumpLane = function(tsFrom, tsTo) {
					hideTip();
					var patch = { drillMode: 'timeline' };
					if (lane.is_app || lane.is_host)
						patch.q = lane.label;
					else
						patch.source = lane.source;
					if (tsFrom && tsTo) {
						patch.ts_from = tsFrom;
						patch.ts_to = tsTo;
					}
					applyVisualFilter(patch, false);
				};

				var bars = segs.map(function(sg) {
					var sTs = Number(sg.s || minTs);
					var eTs = Number(sg.e || sTs);
					var leftPct = Math.max(0, Math.min(99.2, ((sTs - minTs) / span) * 100));
					var widthPct = Math.max(0.6, ((Math.max(eTs, sTs) - sTs) / span) * 100);
					if (leftPct + widthPct > 100)
						widthPct = Math.max(0.5, 100 - leftPct);
					var durSec = Math.max(1, eTs - sTs);
					var titleTxt = dispLbl + ' · ' + formatClock(sTs) + (eTs > sTs ? (' – ' + formatShortTime(eTs)) : '');
					var lines = [
						_('Hits: %d · Duration: %s').format(sg.count || 1, formatDurationCompact(durSec)),
						_('Click Gantt bar to inspect logs in this window')
					];
					return E('div', {
						class: 'aq-gantt-bar',
						style: 'left:' + leftPct.toFixed(2) + '%;width:' + widthPct.toFixed(2) + '%;background:' + laneColor,
						mouseenter: function(ev) { showTip(ev, titleTxt, lines); },
						mousemove: function(ev) { showTip(ev, titleTxt, lines); },
						mouseleave: hideTip,
						click: function() { jumpLane(Math.max(1, sTs - 2), eTs + 2); }
					});
				});

				return E('div', { class: 'aq-gantt-row aq-gantt-lane' }, [
					E('div', {
						class: 'aq-gantt-label',
						title: dispLbl,
						mouseenter: function(ev) {
							showTip(ev, dispLbl, [
								_('%d hits total · active %s').format(lane.total || 0, formatDurationCompact(lane.active_sec || 0)),
								_('Click to open filtered logs for this target')
							]);
						},
						mouseleave: hideTip,
						click: function() { jumpLane(0, 0); }
					}, [
						E('span', { class: 'aq-gantt-dot', style: 'background:' + laneColor }),
						E('span', {
							class: 'aq-gantt-label-txt' + (lane.is_host ? ' aq-mono' : ''),
							style: lane.is_app ? 'font-weight:600' : ''
						}, [dispLbl])
					]),
					E('div', { class: 'aq-gantt-track' }, bars),
					E('div', { class: 'aq-gantt-stat' }, [
						E('strong', {}, [String(lane.total || 0)]),
						' · ' + formatDurationCompact(lane.active_sec || 0)
					])
				]);
			});

			var legend = E('div', { class: 'aq-gantt-legend' }, series.map(function(s) {
				return E('span', { class: 'aq-gantt-leg-item' }, [
					E('span', { class: 'aq-gantt-dot', style: 'background:' + s.color }),
					s.label
				]);
			}));

			var zoomResetBtn = (state.filterTsFrom > 0 || state.filterTsTo > 0) ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				click: function() { applyVisualFilter({ ts_from: 0, ts_to: 0 }, false); }
			}, [_('Reset Time Slice')]) : null;

			return E('div', { class: 'aq-gantt-box' }, [
				E('div', { class: 'aq-gantt-head' }, [
					E('div', { style: 'font-size:12.5px;font-weight:600;color:var(--aq-text)' }, [
						_('Application Activity Gantt Chart (Top %d)').format(lanes.length)
					]),
					E('div', { style: 'display:flex;align-items:center;gap:10px;flex-wrap:wrap' }, [
						legend,
						zoomResetBtn
					])
				]),
				E('div', { class: 'aq-gantt-scroll' }, [
					E('div', { class: 'aq-gantt-grid' }, [pulseRow, rulerRow].concat(laneRows))
				]),
				E('div', { class: 'aq-gantt-foot' }, [
					E('span', {}, [_('Each horizontal bar represents a continuous activity session. Click any Gantt bar to jump to its detailed logs, or click a pulse column to zoom into a time slice.')]),
					E('span', { class: 'aq-mono' }, [
						formatClock(minTs) + ' – ' + formatClock(maxTs) + ' (' + formatDurationCompact(span) + ')'
					])
				])
			]);
		}

		function renderEngineSummaryPills(sources) {
			if (!sources || typeof sources !== 'object')
				return null;
			var order = [
				['tls_sni', _('TLS'), 'is-good'],
				['quic_sni', _('QUIC'), 'is-good'],
				['http_host', _('HTTP'), 'is-accent'],
				['audit_sni', _('SNI'), ''],
				['audit_dns', _('DNS'), ''],
				['oaf_bytes', _('OAF'), 'is-accent'],
				['bt_dpi', _('BT'), 'is-warn'],
				['elephant', _('Bulk'), 'is-warn'],
				['port_sig', _('Port'), '']
			];
			var pills = [];
			order.forEach(function(item) {
				var cnt = Number(sources[item[0]] || 0);
				if (cnt > 0) {
					pills.push(E('span', {
						class: 'aq-drill-tag' + (item[2] ? (' ' + item[2]) : '')
					}, [item[1] + ' ' + cnt]));
				}
			});
			return pills.length ? E('div', { class: 'aq-audit-eng-pills' }, pills) : null;
		}

		function renderLatestHitCell(latest, gMeta) {
			if (!latest)
				return E('span', { class: 'aq-note', style: 'margin:0' }, ['—']);
			var protoStr = latest.proto === 17 ? 'UDP' : 'TCP';
			var grpName = latest.audit_grp > 0 ? groupDisplayName(latest.audit_grp, gMeta, '') : '';
			return E('div', { class: 'aq-audit-latest' }, [
				E('div', { style: 'display:flex;align-items:center;gap:6px;flex-wrap:wrap' }, [
					E('span', { class: 'aq-mono aq-note', style: 'margin:0' }, [formatClock(latest.ts)]),
					latest.app_name
						? E('strong', {}, [_(latest.app_name)])
						: (grpName ? E('span', { class: 'aq-drill-tag is-accent' }, ['#' + latest.audit_grp + ' ' + grpName]) : null),
					E('span', {
						class: 'aq-drill-tag' + (latest.source === 'quic_sni' || latest.source === 'tls_sni' ? ' is-good' : (latest.source === 'bt_dpi' ? ' is-warn' : ''))
					}, [auditSourceLabel(latest.source)])
				]),
				latest.host
					? E('div', { class: 'aq-audit-latest-host' }, [latest.host])
					: (latest.dst ? E('div', { class: 'aq-mono aq-note', style: 'margin:0' }, [protoStr + ' ' + latest.dst + ':' + latest.dport]) : null)
			]);
		}

		/* --- Inline Linked Live Preview inside Visual Studio (Aggregated by Device unless filtered to 1 device) --- */
		function buildLinkedEventsCard() {
			var st = state.status || {};
			var gMeta = st.group_meta || {};
			var totalShown = hasActiveFilters() ? state.eventsTotal : ((st.ring_summary && st.ring_summary.total_in_ring) || 0);

			if (!state.filterDev) {
				var devList = hasActiveFilters()
					? (state.eventsDevices || [])
					: ((st.log_device_groups && st.log_device_groups.length) ? st.log_device_groups : (st.devices || []));
				var visibleDevs = devList.slice(0, 8);
				var devRows = visibleDevs.map(function(d) {
					var info = resolveDevice(d.mac, d.ip, hints, devNamesMap(), d);
					var targetKey = d.mac || d.ip;
					var dispIp = info.ip || d.ip || '';
					var chips = [];
					(d.top_apps || []).slice(0, 3).forEach(function(a) {
						chips.push(E('button', {
							type: 'button',
							class: 'aq-btn-xs',
							click: function(ev) {
								ev.stopPropagation();
								applyVisualFilter({ device: targetKey, q: a.name }, true);
							}
						}, [_(a.name) + ' (' + a.count + ')']));
					});
					(d.top_hosts || []).slice(0, 2).forEach(function(h) {
						chips.push(E('button', {
							type: 'button',
							class: 'aq-btn-xs aq-mono',
							click: function(ev) {
								ev.stopPropagation();
								applyVisualFilter({ device: targetKey, q: h.name }, true);
							}
						}, [truncLabel(h.name, 26) + ' (' + h.count + ')']));
					});

					return E('tr', {
						class: 'aq-audit-dev-row',
						click: function() { applyVisualFilter({ device: targetKey }, true); }
					}, [
						E('td', { class: 'aq-wrap' }, [
							E('div', { class: 'aq-dev-head' }, [
								E('strong', {}, [info.name || dispIp || d.mac]),
								deviceSourceBadge(info.source),
								makeRenameBtn(d.mac || info.mac, info)
							]),
							E('div', { class: 'aq-mono aq-note', style: 'margin:0' }, [
								dispIp + (dispIp && d.mac ? ' · ' : '') + (d.mac || '')
							])
						]),
						E('td', { class: 'aq-mono' }, [
							E('strong', {}, [_('%d events').format(d.events || 0)]),
							E('div', { class: 'aq-note', style: 'margin:0' }, [
								(d.last_ts ? formatClock(d.last_ts) : '—') +
								(d.unique_domains ? (' · ' + _('%d domains').format(d.unique_domains)) : '')
							])
						]),
						E('td', { class: 'aq-wrap' }, [
							chips.length
								? E('div', { class: 'aq-cat-chips' }, chips)
								: E('span', { class: 'aq-note', style: 'margin:0' }, ['—'])
						]),
						E('td', { class: 'aq-wrap' }, [renderLatestHitCell(d.latest, gMeta)]),
						E('td', {}, [
							E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm',
								click: function(ev) {
									ev.stopPropagation();
									applyVisualFilter({ device: targetKey }, true);
								}
							}, [_('Details ▸')])
						])
					]);
				});

				if (!devRows.length) {
					devRows.push(E('tr', {}, [
						E('td', { colspan: 5, class: 'aq-note' }, [
							state.eventsLoading ? _('Loading audit events…') : _('No LAN devices match the active filters.')
						])
					]));
				}

				return qos.card(
					hasActiveFilters() ? _('Matching LAN Devices (Click to Drill Down)') : _('Recent Activity by LAN Device'),
					qos.badge(_('%d devices · %d events').format(devList.length, totalShown), devList.length > 0 ? 'good' : ''),
					[
						E('div', { class: 'aq-table-wrap' }, [
							E('table', { class: 'aq-table' }, [
								E('thead', {}, [E('tr', {}, [
									E('th', {}, [_('LAN Device')]),
									E('th', {}, [_('Events / Last Seen')]),
									E('th', {}, [_('Top Apps & Domains')]),
									E('th', {}, [_('Latest Access')]),
									E('th', {}, [_('Action')])
								])]),
								E('tbody', {}, devRows)
							])
						]),
						E('div', { class: 'aq-actions-row' }, [
							E('button', {
								type: 'button',
								class: 'btn cbi-button cbi-button-apply aq-btn-sm',
								click: function() { state.tab = 'logs'; renderTabBar(); renderFilterBar(); renderTabBody(); fetchEvents(); }
							}, [_('Open Full Behavior Log (%d) ▸').format(totalShown)]),
							E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm',
								disabled: state.exporting ? 'disabled' : null,
								click: exportCsv
							}, [state.exporting ? _('Exporting…') : _('Export CSV')])
						])
					]
				);
			}

			var list = state.events || [];
			var visible = list.slice(0, 10);
			var rows = visible.map(function(e) {
				var protoStr = e.proto === 17 ? 'UDP' : 'TCP';
				var grpName = e.audit_grp > 0 ? groupDisplayName(e.audit_grp, gMeta, '') : '—';
				return E('tr', {}, [
					E('td', { class: 'aq-mono' }, [formatClock(e.ts)]),
					E('td', { class: 'aq-wrap' }, [
						e.app_name ? E('strong', {}, [_(e.app_name)]) : E('span', { class: 'aq-note', style: 'margin:0' }, [_('General Traffic')]),
						e.audit_grp > 0 ? E('span', { class: 'aq-drill-tag is-accent', style: 'margin-left:6px' }, ['#' + e.audit_grp + ' ' + grpName]) : null
					]),
					E('td', { class: 'aq-wrap' }, [
						e.host ? E('span', { class: 'aq-mono', style: 'color:var(--aq-accent);font-weight:600;margin-right:6px' }, [e.host]) : null,
						E('span', { class: 'aq-mono aq-note' }, [protoStr + ' ' + e.dst + ':' + e.dport])
					]),
					E('td', {}, [
						E('span', {
							class: 'aq-drill-tag' + (e.source === 'quic_sni' || e.source === 'tls_sni' ? ' is-good' : (e.source === 'bt_dpi' ? ' is-warn' : ''))
						}, [auditSourceLabel(e.source)])
					])
				]);
			});

			if (!rows.length) {
				rows.push(E('tr', {}, [
					E('td', { colspan: 4, class: 'aq-note' }, [
						state.eventsLoading ? _('Loading audit events…') : _('No behavior audit events match the active filters.')
					])
				]));
			}

			return qos.card(
				_('Selected Device Recent Events (Linked Preview)'),
				qos.badge(_('%d events').format(totalShown), totalShown > 0 ? 'good' : ''),
				[
					E('div', { class: 'aq-table-wrap' }, [
						E('table', { class: 'aq-table' }, [
							E('thead', {}, [E('tr', {}, [
								E('th', {}, [_('Time')]),
								E('th', {}, [_('App / Meter Group')]),
								E('th', {}, [_('Domain (SNI/Host) & Remote Endpoint')]),
								E('th', {}, [_('Engine')])
							])]),
							E('tbody', {}, rows)
						])
					]),
					E('div', { class: 'aq-actions-row' }, [
						E('button', {
							type: 'button',
							class: 'btn cbi-button cbi-button-apply aq-btn-sm',
							click: function() { state.tab = 'logs'; renderTabBar(); renderFilterBar(); renderTabBody(); fetchEvents(); }
						}, [_('Open Device Drill-Down (%d) ▸').format(totalShown)]),
						E('button', {
							type: 'button',
							class: 'btn cbi-button aq-btn-sm',
							disabled: state.exporting ? 'disabled' : null,
							click: exportCsv
						}, [state.exporting ? _('Exporting…') : _('Export CSV')])
					])
				]
			);
		}

		function renderVisualTab() {
			return E('div', {}, [
				E('div', { class: 'aq-viz-grid' }, [
					buildThroughputCard(),
					buildDonutCard(),
					buildSankeyCard(),
					buildTimelineAndDomainsCard()
				]),
				buildLinkedEventsCard()
			]);
		}

		function renderRankingTab() {
			var st = state.status || {};
			var mib = st.audit_mib || { available: false, enabled: false, groups: [], total_bytes: 0 };
			var gMeta = st.group_meta || {};
			var totalBytes = Math.max(1, Number(mib.total_bytes || 0));

			var groups = (mib.groups || []).filter(function(g) {
				return (g.total_bytes > 0 || g.total_pkts > 0 || g.ul_kbps > 0 || g.dl_kbps > 0 || g.label !== '');
			});

			var rows = groups.map(function(g) {
				var r = state.rates[String(g.grp)] || { ul: 0, dl: 0 };
				var share = mib.total_bytes > 0 ? Math.min(100, (Number(g.total_bytes || 0) / totalBytes) * 100) : 0;
				var friendly = groupDisplayName(g.grp, gMeta, g.label);
				var limSummary = formatGroupLimitSummary(g.ul_kbps, g.dl_kbps);
				var isLimited = limSummary !== '';
				var dropCnt = Number(g.drop_pkts || ((g.ul_drop || 0) + (g.dl_drop || 0)) || 0);
				var openFn = function(ev) {
					if (ev) ev.stopPropagation();
					applyVisualFilter({ reset: true, grp: g.grp }, true);
				};

				return E('tr', { class: 'aq-row-drill', click: openFn, title: _('Click to view audit events in this group') }, [
					E('td', { class: 'aq-wrap' }, [
						E('strong', {}, [friendly]),
						E('div', { class: 'aq-note aq-mono', style: 'margin:2px 0 0' }, [
							_('Group #%d').format(g.grp) +
								(g.label ? (' · ' + g.label) : '')
						])
					]),
					E('td', { class: 'aq-mono' }, [
						E('span', { style: r.ul > 0 ? 'color:var(--aq-accent);font-weight:600' : 'color:var(--aq-muted)' }, [qos.formatBps(r.ul)])
					]),
					E('td', { class: 'aq-mono' }, [
						E('span', { style: r.dl > 0 ? 'color:var(--aq-good);font-weight:600' : 'color:var(--aq-muted)' }, [qos.formatBps(r.dl)])
					]),
					E('td', { class: 'aq-mono' }, [qos.formatBytes(g.ul_bytes || 0)]),
					E('td', { class: 'aq-mono' }, [qos.formatBytes(g.dl_bytes || 0)]),
					E('td', { class: 'aq-mono' }, [
						E('strong', {}, [qos.formatBytes(g.total_bytes || 0)]),
						E('div', { class: 'aq-note', style: 'margin:0' }, [_('%d pkts').format(g.total_pkts || 0)])
					]),
					E('td', { class: 'aq-mono' }, [
						isLimited ? E('span', { class: 'aq-limit-tag' }, [limSummary]) : E('span', { class: 'aq-note', style: 'margin:0' }, ['—']),
						dropCnt > 0 ? E('div', { class: 'aq-note', style: 'margin:2px 0 0;font-size:10.5px;color:var(--aq-warn)' }, [_('%d dropped').format(dropCnt)]) : null
					]),
					E('td', { class: 'aq-mono' }, [
						E('span', { class: 'aq-rank-bar' }, [E('span', { style: 'width:' + share.toFixed(1) + '%' })]),
						share.toFixed(1) + '%'
					]),
					E('td', {}, [
						E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm', click: openFn }, [_('Logs ▸')])
					])
				]);
			});

			if (!rows.length) {
				rows.push(E('tr', {}, [
					E('td', { colspan: 9, class: 'aq-note' }, [
						!mib.available
							? _('Kernel DPI group stats interface (/proc/airoha_dpi/group_stats) is not available on this kernel.')
							: _('No group meter traffic recorded yet. Classified internet traffic tracked by kmod-airoha-dpi will increment per-category counters automatically.')
					])
				]));
			}

			var hwNote = mib.available
				? (mib.hw_acnt
					? _('Meter engine: AN7581 QDMA 64-bit HW ACNT_G0 + kmod-airoha-dpi · %d active rate-limited group(s)').format(mib.rate_limited_groups || 0)
					: _('Meter engine: kmod-airoha-dpi (/proc/airoha_dpi/group_stats) · %d active rate-limited group(s)').format(mib.rate_limited_groups || 0))
				: '';

			var dpiAvailRank = !!(st.dpi && st.dpi.available);
			var rankBadge = mib.hw_acnt
				? qos.badge(_('0% Steady CPU · 31 QDMA Groups'), mib.enabled ? 'good' : '')
				: qos.badge(_('SW DPI Meter (Pre-Offload Only)'), 'warn');
			var rankNote = mib.hw_acnt
				? _('Tracks full wire-speed upload & download bytes via AN7581 QDMA0/QDMA1 64-bit hardware accounting (ACNT_G0) merged with first-packet DPI across 31 bidirectional category/app buckets (groups 1..31), at 0% steady-state CPU.')
				: _('Tracks upload & download bytes via kmod-airoha-dpi group meters across 31 bidirectional category/app buckets (groups 1..31), independent of per-device host limits. Click any row to inspect matching domains and devices.');
			return qos.card(
				_('Real-Time Group Traffic Ranking (/proc/airoha_dpi/group_stats)'),
				E('div', { style: 'display:flex;align-items:center;gap:8px;flex-wrap:wrap' }, [
					rankBadge,
					dpiAvailRank ? E('a', {
						href: L.url('admin/network/airoha_qos/applimit'),
						class: 'btn cbi-button aq-btn-sm'
					}, [_('QoS App & Domain Limits ↗')]) : null
				]),
				[
					E('p', { class: 'aq-note', style: 'margin:0 0 10px' }, [
						rankNote
					]),
					E('div', { class: 'aq-table-wrap' }, [
						E('table', { class: 'aq-table' }, [
							E('thead', {}, [E('tr', {}, [
								E('th', {}, [_('Category / App Group')]),
								E('th', {}, [_('Live UL')]),
								E('th', {}, [_('Live DL')]),
								E('th', {}, [_('Total UL')]),
								E('th', {}, [_('Total DL')]),
								E('th', {}, [_('Total Traffic')]),
								E('th', {}, [_('QoS Limit')]),
								E('th', {}, [_('Share')]),
								E('th', {}, [_('Action')])
							])]),
							E('tbody', {}, rows)
						])
					]),
					hwNote ? E('p', { class: 'aq-note aq-mono', style: 'margin:10px 0 0' }, [hwNote]) : null
				]
			);
		}

		function renderLogsTab() {
			var st = state.status || {};
			var gMeta = st.group_meta || {};
			var devs = (st.devices || []).slice();
			var seenMerge = {};
			devs.forEach(function(d) {
				var k = d.mac || d.ip;
				if (k) seenMerge[k] = true;
			});
			(state.eventsDevices || []).forEach(function(d) {
				var k = d.mac || d.ip;
				if (k && !seenMerge[k]) {
					seenMerge[k] = true;
					devs.push(d);
				}
			});
			var composing = false;

			var searchInp = E('input', {
				type: 'search',
				value: state.filterQ,
				placeholder: _('Search domain / SNI, app, IP, MAC, or port…'),
				compositionstart: function() { composing = true; },
				compositionend: function(ev) {
					composing = false;
					applyVisualFilter({ q: ev.target.value }, false);
				},
				keydown: function(ev) {
					if (ev.key === 'Enter')
						applyVisualFilter({ q: ev.target.value }, false);
				},
				change: function(ev) {
					if (composing) return;
					applyVisualFilter({ q: ev.target.value }, false);
				}
			});

			var devOpts = [E('option', { value: '' }, [_('All LAN Devices')])];
			var seenDev = {};
			devs.forEach(function(d) {
				var val = d.mac || d.ip;
				if (!val || seenDev[val]) return;
				seenDev[val] = true;
				var info = resolveDevice(d.mac, d.ip, hints, devNamesMap(), d);
				var dispIp = info.ip || d.ip || d.mac;
				var lbl = (info.name ? (info.name + ' · ') : '') + dispIp + ' (' + d.events + ')';
				devOpts.push(E('option', { value: val, selected: state.filterDev === val ? 'selected' : null }, [lbl]));
			});
			var devSel = E('select', {
				change: function(ev) { applyVisualFilter({ device: ev.target.value }, false); }
			}, devOpts);

			var grpOpts = [E('option', { value: '0' }, [_('All Groups')])];
			Object.keys(gMeta).sort(function(a, b) { return Number(a) - Number(b); }).forEach(function(k) {
				var gm = gMeta[k];
				grpOpts.push(E('option', {
					value: String(gm.grp),
					selected: Number(state.filterGrp) === Number(gm.grp) ? 'selected' : null
				}, ['#' + gm.grp + ' · ' + _(gm.name || gm.label)]));
			});
			var grpSel = E('select', {
				change: function(ev) { applyVisualFilter({ grp: Number(ev.target.value || 0) }, false); }
			}, grpOpts);

			var srcSel = E('select', {
				change: function(ev) { applyVisualFilter({ source: ev.target.value }, false); }
			}, [
				['', _('All Engines')],
				['tls_sni', _('TLS SNI (Matched App)')],
				['quic_sni', _('QUIC (HTTP/3) SNI')],
				['http_host', _('HTTP Host')],
				['audit_sni', _('General TLS SNI')],
				['audit_dns', _('DNS Query')],
				['oaf_bytes', _('OAF Bytes')],
				['bt_dpi', _('Anti-BT DPI')],
				['elephant', _('Elephant')]
			].map(function(p) {
				return E('option', { value: p[0], selected: state.filterSrc === p[0] ? 'selected' : null }, [p[1]]);
			}));

			var winSel = E('select', {
				change: function(ev) { applyVisualFilter({ window_sec: Number(ev.target.value || 0) }, false); }
			}, [
				[0, _('Full Ring Buffer')],
				[300, _('Last 5 Minutes')],
				[3600, _('Last 1 Hour')],
				[86400, _('Last 24 Hours')]
			].map(function(p) {
				return E('option', { value: String(p[0]), selected: Number(state.filterWin) === p[0] ? 'selected' : null }, [p[1]]);
			}));

			var clearFilterBtn = hasActiveFilters() ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				click: function() { applyVisualFilter({ reset: true }, false); }
			}, [_('Reset Filters')]) : null;

			var exportBtn = E('button', {
				type: 'button',
				class: 'btn cbi-button cbi-button-action aq-btn-sm',
				disabled: state.exporting ? 'disabled' : null,
				click: exportCsv
			}, [state.exporting ? _('Exporting…') : _('Export CSV')]);

			var modeSwitch = !state.filterDev ? E('div', { class: 'aq-audit-seg' }, [
				E('button', {
					type: 'button',
					class: 'aq-audit-seg-btn' + (state.logViewMode === 'by_device' ? ' is-active' : ''),
					click: function() { state.logViewMode = 'by_device'; renderTabBody(); }
				}, [_('By Device')]),
				E('button', {
					type: 'button',
					class: 'aq-audit-seg-btn' + (state.logViewMode === 'stream' ? ' is-active' : ''),
					click: function() { state.logViewMode = 'stream'; renderTabBody(); }
				}, [_('Flat Stream')])
			]) : null;

			var sortSwitch = (!state.filterDev && state.logViewMode === 'by_device') ? E('div', { class: 'aq-audit-seg' }, [
				E('button', {
					type: 'button',
					class: 'aq-audit-seg-btn' + (state.logSort === 'recent' ? ' is-active' : ''),
					click: function() { state.logSort = 'recent'; renderTabBody(); }
				}, [_('Most Recent')]),
				E('button', {
					type: 'button',
					class: 'aq-audit-seg-btn' + (state.logSort === 'events' ? ' is-active' : ''),
					click: function() { state.logSort = 'events'; renderTabBody(); }
				}, [_('Most Events')])
			]) : null;

			var toolbar = E('div', { class: 'aq-toolbar' }, [
				modeSwitch, sortSwitch,
				searchInp, devSel, grpSel, srcSel, winSel,
				E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm', click: function() { state.pageOffset = 0; fetchEvents(); } }, [_('Filter')]),
				clearFilterBtn,
				exportBtn
			]);

			var ramCap = Math.max(4096, Number((state.status && state.status.ram_spool && state.status.ram_spool.ram_max_entries) || 4096));

			/* =================================================================
			 * LEVEL 1: Aggregated by LAN Device (Default when no single device drilled into)
			 * ================================================================= */
			if (!state.filterDev && state.logViewMode === 'by_device') {
				var grouped = (state.eventsDevices || []).slice();
				if (state.logSort === 'events') {
					grouped.sort(function(a, b) {
						if ((b.events || 0) !== (a.events || 0)) return (b.events || 0) - (a.events || 0);
						return (b.last_ts || 0) - (a.last_ts || 0);
					});
				} else {
					grouped.sort(function(a, b) {
						if ((b.last_ts || 0) !== (a.last_ts || 0)) return (b.last_ts || 0) - (a.last_ts || 0);
						return (b.events || 0) - (a.events || 0);
					});
				}

				var devRows = grouped.map(function(d) {
					var info = resolveDevice(d.mac, d.ip, hints, devNamesMap(), d);
					var targetKey = d.mac || d.ip;
					var dispIp = info.ip || d.ip || '';
					var appChips = (d.top_apps || []).slice(0, 4).map(function(a) {
						return E('button', {
							type: 'button',
							class: 'aq-btn-xs',
							title: _('Drill down into %s on this device').format(_(a.name)),
							click: function(ev) {
								ev.stopPropagation();
								applyVisualFilter({ device: targetKey, q: a.name, drillMode: 'timeline' }, false);
							}
						}, [_(a.name) + ' (' + a.count + ')']);
					});
					var hostChips = (d.top_hosts || []).slice(0, 4).map(function(h) {
						return E('button', {
							type: 'button',
							class: 'aq-btn-xs aq-mono',
							title: _('Drill down into %s on this device').format(h.name),
							click: function(ev) {
								ev.stopPropagation();
								applyVisualFilter({ device: targetKey, q: h.name, drillMode: 'timeline' }, false);
							}
						}, [truncLabel(h.name, 28) + ' (' + h.count + ')']);
					});

					return E('tr', {
						class: 'aq-audit-dev-row',
						click: function() {
							applyVisualFilter({ device: targetKey, drillMode: 'timeline' }, false);
						}
					}, [
						E('td', { class: 'aq-wrap' }, [
							E('div', { class: 'aq-dev-head' }, [
								E('strong', {}, [info.name || dispIp || d.mac]),
								deviceSourceBadge(info.source),
								makeRenameBtn(d.mac || info.mac, info)
							]),
							E('div', { class: 'aq-mono aq-note', style: 'margin:0' }, [
								dispIp + (dispIp && d.mac ? ' · ' : '') + (d.mac || '')
							])
						]),
						E('td', { class: 'aq-mono' }, [
							E('div', { style: 'display:flex;align-items:baseline;gap:6px;flex-wrap:wrap' }, [
								E('strong', { style: 'font-size:14px' }, [String(d.events || 0)]),
								E('span', { class: 'aq-note', style: 'margin:0' }, [
									(d.unique_domains ? _('%d domains').format(d.unique_domains) : _('events'))
								])
							]),
							E('div', { class: 'aq-note', style: 'margin:1px 0 0' }, [
								d.last_ts ? (_('Last: %s').format(formatClock(d.last_ts))) : '—'
							]),
							renderEngineSummaryPills(d.sources)
						]),
						E('td', { class: 'aq-wrap' }, [
							appChips.length
								? E('div', { class: 'aq-cat-chips' }, appChips)
								: null,
							hostChips.length
								? E('div', { class: 'aq-cat-chips', style: appChips.length ? 'margin-top:4px' : '' }, hostChips)
								: null,
							(!appChips.length && !hostChips.length)
								? E('span', { class: 'aq-note', style: 'margin:0' }, ['—'])
								: null
						]),
						E('td', { class: 'aq-wrap' }, [renderLatestHitCell(d.latest, gMeta)]),
						E('td', {}, [
							E('div', { style: 'display:flex;gap:6px;flex-wrap:wrap' }, [
								E('button', {
									type: 'button',
									class: 'btn cbi-button cbi-button-apply aq-btn-sm',
									click: function(ev) {
										ev.stopPropagation();
										applyVisualFilter({ device: targetKey, drillMode: 'timeline' }, false);
									}
								}, [_('Details ▸')]),
								E('button', {
									type: 'button',
									class: 'btn cbi-button aq-btn-sm',
									click: function(ev) {
										ev.stopPropagation();
										applyVisualFilter({ device: targetKey, drillMode: 'chart' }, false);
									}
								}, [_('Gantt Chart')]),
								E('button', {
									type: 'button',
									class: 'btn cbi-button aq-btn-sm',
									click: function(ev) {
										ev.stopPropagation();
										applyVisualFilter({ device: targetKey, drillMode: 'targets' }, false);
									}
								}, [_('By Domain')])
							])
						])
					]);
				});

				if (!devRows.length) {
					devRows.push(E('tr', {}, [
						E('td', { colspan: 5, class: 'aq-note' }, [
							state.eventsLoading
								? _('Loading audit events…')
								: (hasActiveFilters()
									? _('No LAN devices match the active filters.')
									: _('No behavior audit events captured in the ring buffer yet. Browse any website or open an app to watch TLS SNI / QUIC / HTTP events appear immediately.'))
						])
					]));
				}

				return qos.card(
					_('Network Behavior Audit Log (Aggregated by LAN Device)'),
					qos.badge(_('%d devices · %d matched / %d in ring').format(grouped.length, state.eventsTotal, state.eventsRingCount), grouped.length > 0 ? 'good' : ''),
					[
						toolbar,
						E('p', { class: 'aq-note', style: 'margin:0 0 10px' }, [
							_('Grouped by LAN device to eliminate repetitive raw streams. Click any device row (or an app/domain chip) to drill down into that device\'s detailed timeline or deduplicated domain summary.')
						]),
						E('div', { class: 'aq-table-wrap' }, [
							E('table', { class: 'aq-table' }, [
								E('thead', {}, [E('tr', {}, [
									E('th', {}, [_('LAN Device')]),
									E('th', {}, [_('Matching Events / Engines')]),
									E('th', {}, [_('Accessed Apps & Top Domains')]),
									E('th', {}, [_('Latest Access')]),
									E('th', {}, [_('Drill-Down')])
								])]),
								E('tbody', {}, devRows)
							])
						]),
						E('div', { class: 'aq-pager' }, [
							E('span', { class: 'aq-note', style: 'margin:0' }, [
								_('Aggregated across %d matching events (%d-entry RAM buffer). Click a device row to inspect full per-event details.').format(state.eventsTotal, ramCap)
							])
						])
					]
				);
			}

			/* =================================================================
			 * LEVEL 2: Single-Device Drill-Down (when state.filterDev is set)
			 * ================================================================= */
			var drillHeader = null;
			if (state.filterDev) {
				var selDevRec = null;
				(state.eventsDevices || []).forEach(function(d) {
					if ((d.mac && d.mac.toLowerCase() === state.filterDev.toLowerCase()) ||
					    (d.ip && d.ip.toLowerCase() === state.filterDev.toLowerCase()))
						selDevRec = d;
				});
				if (!selDevRec) {
					(st.devices || []).forEach(function(d) {
						if ((d.mac && d.mac.toLowerCase() === state.filterDev.toLowerCase()) ||
						    (d.ip && d.ip.toLowerCase() === state.filterDev.toLowerCase()))
							selDevRec = d;
					});
				}
				var selInfo = resolveDevice(
					(selDevRec && selDevRec.mac) || (state.filterDev.indexOf(':') === 2 ? state.filterDev : ''),
					(selDevRec && selDevRec.ip) || (state.filterDev.indexOf(':') !== 2 ? state.filterDev : ''),
					hints,
					devNamesMap(),
					selDevRec
				);
				var selIp = selInfo.ip || (selDevRec && selDevRec.ip) || '';
				var selMac = selInfo.mac || (selDevRec && selDevRec.mac) || '';
				var tgtCnt = (state.eventsTargets || []).length;
				var spanStr = (selDevRec && selDevRec.first_ts && selDevRec.last_ts)
					? (formatClock(selDevRec.first_ts) + ' – ' + formatClock(selDevRec.last_ts))
					: '—';

				drillHeader = E('div', { class: 'aq-audit-drill-bar' }, [
					E('div', { class: 'aq-audit-drill-left' }, [
						E('button', {
							type: 'button',
							class: 'btn cbi-button aq-btn-sm',
							click: function() {
								state.logViewMode = 'by_device';
								applyVisualFilter({ device: '' }, false);
							}
						}, [_('← All Devices')]),
						E('div', { class: 'aq-audit-drill-meta' }, [
							E('div', { class: 'aq-dev-head' }, [
								E('strong', { style: 'font-size:14px' }, [selInfo.name || selIp || state.filterDev]),
								deviceSourceBadge(selInfo.source),
								makeRenameBtn(selMac, selInfo)
							]),
							E('div', { class: 'aq-mono aq-note', style: 'margin:0' }, [
								selIp + (selIp && selMac ? ' · ' : '') + selMac +
								' · ' + _('%d events').format(state.eventsTotal) +
								(selDevRec && selDevRec.unique_domains ? (' · ' + _('%d unique domains').format(selDevRec.unique_domains)) : '') +
								(spanStr !== '—' ? (' · ' + spanStr) : '')
							])
						])
					]),
					E('div', { class: 'aq-audit-drill-right' }, [
						E('div', { class: 'aq-audit-seg' }, [
							E('button', {
								type: 'button',
								class: 'aq-audit-seg-btn' + (state.drillViewMode === 'timeline' ? ' is-active' : ''),
								click: function() { state.drillViewMode = 'timeline'; renderTabBody(); }
							}, [_('List (%d)').format(state.eventsTotal)]),
							E('button', {
								type: 'button',
								class: 'aq-audit-seg-btn' + (state.drillViewMode === 'chart' ? ' is-active' : ''),
								click: function() { state.drillViewMode = 'chart'; renderTabBody(); }
							}, [_('Gantt Chart')]),
							E('button', {
								type: 'button',
								class: 'aq-audit-seg-btn' + (state.drillViewMode === 'targets' ? ' is-active' : ''),
								click: function() { state.drillViewMode = 'targets'; renderTabBody(); }
							}, [_('By Domain / App (%d)').format(tgtCnt)])
						])
					])
				]);

				/* Level 2C: Compact Native Application Activity Gantt Chart (no duplicate vertical list below) */
				if (state.drillViewMode === 'chart') {
					return qos.card(
						_('Device Behavior Audit Detail (Gantt Chart)'),
						qos.badge(_('%d matched / %d in ring').format(state.eventsTotal, state.eventsRingCount), state.eventsTotal > 0 ? 'good' : ''),
						[
							toolbar,
							drillHeader,
							buildDeviceGanttChart(state.eventsTimeline)
						]
					);
				}

				/* Level 2B: Deduplicated By Domain / App summary inside the drilled-down device */
				if (state.drillViewMode === 'targets') {
					var tRows = (state.eventsTargets || []).map(function(t) {
						var protoStr = t.proto === 17 ? 'UDP' : 'TCP';
						var grpName = t.audit_grp > 0 ? groupDisplayName(t.audit_grp, gMeta, '') : '—';
						var filterToken = t.host || t.app_name || '';
						var timeSpan = (t.first_ts && t.last_ts && t.first_ts !== t.last_ts)
							? (formatClock(t.first_ts) + ' – ' + formatClock(t.last_ts))
							: formatClock(t.last_ts);

						return E('tr', {}, [
							E('td', { class: 'aq-wrap' }, [
								t.host
									? E('div', { class: 'aq-mono', style: 'color:var(--aq-accent);font-weight:600;word-break:break-all' }, [t.host])
									: null,
								E('div', { style: 'display:flex;align-items:center;gap:6px;flex-wrap:wrap;margin-top:' + (t.host ? '2px' : '0') }, [
									t.app_name
										? E('strong', {}, [_(t.app_name)])
										: E('span', { class: 'aq-note', style: 'margin:0' }, [_('General Traffic')]),
									t.audit_grp > 0
										? E('span', { class: 'aq-drill-tag is-accent' }, ['#' + t.audit_grp + ' ' + grpName])
										: null
								]),
								t.sample_dst
									? E('div', { class: 'aq-mono aq-note', style: 'margin:2px 0 0' }, [
										protoStr + ' ' + t.sample_dst + ':' + t.sample_dport +
										(t.unique_endpoints > 1 ? (' ' + _('+ %d more endpoints').format(t.unique_endpoints - 1)) : '')
									])
									: null
							]),
							E('td', { class: 'aq-mono' }, [
								E('strong', { style: 'font-size:13.5px' }, [String(t.count || 0)]),
								t.bytes > 0 ? E('div', { class: 'aq-note', style: 'margin:0' }, [qos.formatBytes(t.bytes)]) : null
							]),
							E('td', { class: 'aq-mono' }, [timeSpan]),
							E('td', {}, [
								E('span', {
									class: 'aq-drill-tag' + (t.source === 'quic_sni' || t.source === 'tls_sni' ? ' is-good' : (t.source === 'bt_dpi' ? ' is-warn' : ''))
								}, [auditSourceLabel(t.source)])
							]),
							E('td', {}, [qos.queueTag(t.cos)]),
							E('td', {}, [
								E('button', {
									type: 'button',
									class: 'btn cbi-button aq-btn-sm',
									click: function() {
										if (filterToken) {
											applyVisualFilter({ q: filterToken, drillMode: 'timeline' }, false);
										} else {
											applyVisualFilter({ source: t.source, drillMode: 'timeline' }, false);
										}
									}
								}, [_('Timestamps ▸')])
							])
						]);
					});

					if (!tRows.length) {
						tRows.push(E('tr', {}, [
							E('td', { colspan: 6, class: 'aq-note' }, [
								state.eventsLoading ? _('Loading audit events…') : _('No matching events for this device.')
							])
						]));
					}

					return qos.card(
						_('Device Behavior Audit Detail (Deduplicated by Domain / App)'),
						qos.badge(_('%d unique targets · %d events').format(tRows.length && state.eventsTargets.length ? state.eventsTargets.length : 0, state.eventsTotal), state.eventsTotal > 0 ? 'good' : ''),
						[
							toolbar,
							drillHeader,
							E('div', { class: 'aq-table-wrap' }, [
								E('table', { class: 'aq-table' }, [
									E('thead', {}, [E('tr', {}, [
										E('th', {}, [_('Domain / App / Meter Group')]),
										E('th', {}, [_('Hits / Sampled Traffic')]),
										E('th', {}, [_('Active Window')]),
										E('th', {}, [_('Engine')]),
										E('th', {}, [_('QoS')]),
										E('th', {}, [_('Detail')])
									])]),
									E('tbody', {}, tRows)
								])
							])
						]
					);
				}
			}

			/* =================================================================
			 * LEVEL 2A (Single-Device Timeline) OR Cross-Device Flat Stream
			 * ================================================================= */
			var singleDeviceMode = !!state.filterDev;
			var rows = (state.events || []).map(function(e) {
				var dev = resolveDevice(e.mac, e.src, hints, devNamesMap());
				var protoStr = e.proto === 17 ? 'UDP' : 'TCP';
				var grpName = e.audit_grp > 0 ? groupDisplayName(e.audit_grp, gMeta, '') : '—';
				var subIp = dev.ipv4 || e.src;

				var cols = [
					E('td', { class: 'aq-mono' }, [formatClock(e.ts)])
				];
				if (!singleDeviceMode) {
					cols.push(E('td', { class: 'aq-wrap' }, [
						E('div', { class: 'aq-dev-head' }, [
							E('a', {
								href: '#',
								style: 'font-weight:600;color:var(--aq-text);text-decoration:none',
								title: _('Drill down into this device'),
								click: function(ev) {
									ev.preventDefault();
									applyVisualFilter({ device: dev.mac || e.src, drillMode: 'timeline' }, false);
								}
							}, [dev.name || subIp]),
							deviceSourceBadge(dev.source),
							makeRenameBtn(dev.mac, dev)
						]),
						E('div', { class: 'aq-mono aq-note', style: 'margin:0' }, [
							subIp + (dev.mac ? (' · ' + dev.mac) : '')
						])
					]));
				}
				cols.push(
					E('td', { class: 'aq-wrap' }, [
						e.app_name ? E('strong', {}, [_(e.app_name)]) : E('span', { class: 'aq-note', style: 'margin:0' }, [_('General Traffic')]),
						e.audit_grp > 0 ? E('div', { class: 'aq-note', style: 'margin:2px 0 0' }, [
							E('span', { class: 'aq-drill-tag is-accent' }, ['#' + e.audit_grp + ' ' + grpName])
						]) : null
					]),
					E('td', { class: 'aq-wrap' }, [
						e.host ? E('div', { class: 'aq-mono', style: 'color:var(--aq-accent);font-weight:600;word-break:break-all' }, [e.host]) : null,
						E('div', { class: 'aq-mono aq-note', style: 'margin:0' }, [protoStr + ' ' + e.dst + ':' + e.dport])
					]),
					E('td', {}, [
						E('span', {
							class: 'aq-drill-tag' + (e.source === 'quic_sni' || e.source === 'tls_sni' ? ' is-good' : (e.source === 'bt_dpi' ? ' is-warn' : ''))
						}, [auditSourceLabel(e.source)])
					]),
					E('td', {}, [
						qos.queueTag(e.cos)
					])
				);
				return E('tr', {}, cols);
			});

			var colCount = singleDeviceMode ? 5 : 6;
			if (!rows.length) {
				rows.push(E('tr', {}, [
					E('td', { colspan: colCount, class: 'aq-note' }, [
						state.eventsLoading
							? _('Loading audit events…')
							: (hasActiveFilters()
								? _('No behavior audit events match the active filters.')
								: _('No behavior audit events captured in the ring buffer yet. Browse any website or open an app to watch TLS SNI / QUIC / HTTP events appear immediately.'))
					])
				]));
			}

			var startIdx = state.eventsTotal > 0 ? (state.pageOffset + 1) : 0;
			var endIdx = Math.min(state.eventsTotal, state.pageOffset + (state.events || []).length);
			var hasPrev = state.pageOffset > 0;
			var hasNext = (state.pageOffset + state.pageLimit) < state.eventsTotal;

			var headCols = [E('th', {}, [_('Time')])];
			if (!singleDeviceMode)
				headCols.push(E('th', {}, [_('LAN Device')]));
			headCols.push(
				E('th', {}, [_('App / Meter Group')]),
				E('th', {}, [_('Domain (SNI/Host) & Remote Endpoint')]),
				E('th', {}, [_('Engine')]),
				E('th', {}, [_('QoS')])
			);

			return qos.card(
				singleDeviceMode
					? _('Device Behavior Audit Detail (Timeline)')
					: _('Network Behavior Audit Log (Flat Chronological Stream)'),
				qos.badge(_('%d matched / %d in ring').format(state.eventsTotal, state.eventsRingCount), state.eventsTotal > 0 ? 'good' : ''),
				[
					toolbar,
					drillHeader,
					E('div', { class: 'aq-table-wrap' }, [
						E('table', { class: 'aq-table' }, [
							E('thead', {}, [E('tr', {}, headCols)]),
							E('tbody', {}, rows)
						])
					]),
					E('div', { class: 'aq-pager' }, [
						E('span', { class: 'aq-note', style: 'margin:0' }, [
							_('Showing %d–%d of %d matching events (%d-entry RAM buffer, newest first).').format(
								startIdx, endIdx, state.eventsTotal, ramCap
							)
						]),
						E('div', { style: 'display:flex;gap:8px' }, [
							E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm',
								disabled: !hasPrev ? 'disabled' : null,
								click: function() {
									state.pageOffset = Math.max(0, state.pageOffset - state.pageLimit);
									fetchEvents();
								}
							}, [_('← Previous')]),
							E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm',
								disabled: !hasNext ? 'disabled' : null,
								click: function() {
									state.pageOffset += state.pageLimit;
									fetchEvents();
								}
							}, [_('Next →')])
						])
					])
				]
			);
		}

		function renderDevicesTab() {
			var st = state.status || {};
			var devs = st.devices || [];

			var rows = devs.map(function(d) {
				var info = resolveDevice(d.mac, d.ip, hints, devNamesMap(), d);
				var targetKey = d.mac || d.ip;
				var dispIp = info.ip || d.ip || '';
				var appChips = (d.top_apps || []).map(function(a) {
					return E('button', {
						type: 'button',
						class: 'aq-btn-xs',
						click: function() { applyVisualFilter({ reset: true, device: targetKey, q: a.name }, true); }
					}, [_(a.name) + ' (' + a.count + ')']);
				});
				var hostChips = (d.top_hosts || []).map(function(h) {
					return E('button', {
						type: 'button',
						class: 'aq-btn-xs aq-mono',
						click: function() { applyVisualFilter({ reset: true, device: targetKey, q: h.name }, true); }
					}, [h.name + ' (' + h.count + ')']);
				});

				return E('tr', {}, [
					E('td', { class: 'aq-wrap' }, [
						E('div', { class: 'aq-dev-head' }, [
							E('strong', {}, [info.name || dispIp || d.mac]),
							deviceSourceBadge(info.source),
							makeRenameBtn(d.mac || info.mac, info)
						]),
						E('div', { class: 'aq-mono aq-note', style: 'margin:0' }, [
							dispIp + (dispIp && d.mac ? ' · ' : '') + (d.mac || '')
						])
					]),
					E('td', { class: 'aq-mono' }, [
						E('strong', {}, [String(d.events || 0)]),
						E('div', { class: 'aq-note', style: 'margin:0' }, [d.last_ts ? formatClock(d.last_ts) : '—'])
					]),
					E('td', { class: 'aq-mono' }, [
						d.hw_monitored
							? E('div', {}, [
								E('span', { class: 'aq-hw-tag' }, [d.hw_acnt ? _('QDMA HW') : _('Host Limit')]),
								E('div', { style: 'margin-top:2px' }, [
									'↑ ' + qos.formatBytes(d.hw_ul_bytes || 0) + ' / ↓ ' + qos.formatBytes(d.hw_dl_bytes || 0)
								])
							])
							: E('a', {
								href: L.url('admin/network/airoha_qos/hosts'),
								class: 'aq-note',
								style: 'color:var(--aq-accent)'
							}, [_('Add Host Limit for bytes ↗')])
					]),
					E('td', { class: 'aq-wrap' }, [
						appChips.length
							? E('div', { class: 'aq-cat-chips' }, appChips)
							: E('span', { class: 'aq-note', style: 'margin:0' }, ['—'])
					]),
					E('td', { class: 'aq-wrap' }, [
						hostChips.length
							? E('div', { class: 'aq-cat-chips' }, hostChips)
							: E('span', { class: 'aq-note', style: 'margin:0' }, ['—'])
					]),
					E('td', {}, [
						E('div', { style: 'display:flex;gap:6px;flex-wrap:wrap' }, [
							(canWriteView && (d.mac || info.mac)) ? E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm',
								click: function() { openRenameModal(d.mac || info.mac, info); }
							}, [_('Rename')]) : null,
							E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm',
								click: function() { applyVisualFilter({ reset: true, device: targetKey }, true); }
							}, [_('View Logs ▸')])
						])
					])
				]);
			});

			if (!rows.length) {
				rows.push(E('tr', {}, [
					E('td', { colspan: 6, class: 'aq-note' }, [
						_('No LAN devices seen in the audit ring buffer yet.')
					])
				]));
			}

			return qos.card(
				_('Per-Device Behavior Profiles'),
				qos.badge(_('%d devices').format(devs.length), devs.length ? 'good' : ''),
				[
					E('p', { class: 'aq-note', style: 'margin:0 0 10px' }, [
						_('Aggregates recent accessed apps and domains per LAN client MAC/IP, paired with automatic 63-device AN7581 QDMA 64-bit hardware ACNT_G2 byte counters (falling back to host limiter counters when HW accounting is unavailable). Names resolve automatically via custom alias → DHCP hostname → domain fingerprint → MAC vendor, and can be renamed with one click.')
					]),
					E('div', { class: 'aq-table-wrap' }, [
						E('table', { class: 'aq-table' }, [
							E('thead', {}, [E('tr', {}, [
								E('th', {}, [_('LAN Device')]),
								E('th', {}, [_('Events / Last Seen')]),
								E('th', {}, [_('Device HW Traffic')]),
								E('th', {}, [_('Top Apps')]),
								E('th', {}, [_('Top Domains / SNI')]),
								E('th', {}, [_('Action')])
							])]),
							E('tbody', {}, rows)
						])
					])
				]
			);
		}

		function renderTabBody() {
			var node;
			if (state.tab === 'visual')
				node = renderVisualTab();
			else if (state.tab === 'logs')
				node = renderLogsTab();
			else if (state.tab === 'devices')
				node = renderDevicesTab();
			else
				node = renderRankingTab();
			dom.content(tabBodyMount, [node]);
		}

		function renderConfigCard() {
			var st = state.status || {};
			var sto = st.storage || { has_usb_host: false, mounts: [], active_mode: 'ram' };
			var draft = state.cfgDraft || { enabled: true, quic_sni: true, dns_audit: false, storage_mode: 'auto', usb_path: '', retain_days: 7 };
			var canWrite = L.hasViewPermission();
			var dpiAvailCfg = !!((state.status && state.status.dpi) || {}).available;

			function makeToggle(key, title, desc) {
				var cb = E('input', {
					type: 'checkbox',
					checked: draft[key] ? 'checked' : null,
					disabled: (!canWrite || !dpiAvailCfg) ? 'disabled' : null,
					change: function(ev) {
						draft[key] = !!ev.target.checked;
						state.cfgDirty = true;
					}
				});
				return E('label', { class: 'aq-audit-toggle' }, [
					cb,
					E('div', {}, [
						E('div', { style: 'font-weight:600;font-size:13px' }, [title]),
						E('div', { class: 'aq-note', style: 'margin:2px 0 0' }, [desc])
					])
				]);
			}

			var storageControls = [];
			if (sto.has_usb_host) {
				var modeSel = E('select', {
					class: 'aq-sel',
					disabled: !canWrite ? 'disabled' : null,
					change: function(ev) {
						draft.storage_mode = ev.target.value;
						if (draft.storage_mode === 'usb' && !draft.usb_path && (sto.mounts || []).length)
							draft.usb_path = sto.mounts[0].path;
						state.cfgDirty = true;
						renderConfigCard();
					}
				}, [
					E('option', { value: 'ram', selected: draft.storage_mode !== 'usb' ? 'selected' : null }, [_('RAM Buffer Only (Configurable Capacity · Zero Flash Wear)')]),
					E('option', { value: 'usb', selected: draft.storage_mode === 'usb' ? 'selected' : null }, [_('Persist to USB External Disk (Daily Rotated JSONL)')])
				]);

				var mountOpts = (sto.mounts || []).length
					? (sto.mounts || []).map(function(m) {
						return E('option', {
							value: m.path,
							selected: draft.usb_path === m.path ? 'selected' : null
						}, [m.path + ' (' + m.dev + ' · ' + m.fstype + ')']);
					})
					: [E('option', { value: '' }, [_('No writable USB partition mounted')])];

				var mountSel = E('select', {
					class: 'aq-sel',
					disabled: (!canWrite || draft.storage_mode !== 'usb' || !(sto.mounts || []).length) ? 'disabled' : null,
					change: function(ev) {
						draft.usb_path = ev.target.value;
						state.cfgDirty = true;
					}
				}, mountOpts);

				var retainInp = E('input', {
					type: 'number',
					min: '1',
					max: '90',
					value: String(draft.retain_days || 7),
					disabled: (!canWrite || draft.storage_mode !== 'usb') ? 'disabled' : null,
					style: 'width:88px;padding:4px 8px;border:1px solid var(--aq-border-2);border-radius:var(--aq-radius-ctl);background:var(--aq-surface-2);color:var(--aq-text)',
					change: function(ev) {
						draft.retain_days = Math.max(1, Math.min(90, parseInt(ev.target.value, 10) || 7));
						state.cfgDirty = true;
					}
				});

				storageControls.push(E('div', { style: 'display:flex;flex-wrap:wrap;gap:10px;align-items:center' }, [
					E('strong', { style: 'font-size:12.5px' }, [_('Log Storage Mode:')]),
					modeSel,
					draft.storage_mode === 'usb' ? mountSel : null,
					draft.storage_mode === 'usb' ? E('label', { style: 'display:inline-flex;align-items:center;gap:6px;margin:0;font-size:12px' }, [_('Retain days:'), retainInp]) : null
				]));
				storageControls.push(E('p', { class: 'aq-note', style: 'margin:0' }, [
					_('USB host controller detected on this board. USB mode writes daily rotated JSONL files under <usb>/airoha-audit/ and never touches internal NAND/NOR flash.')
				]));
			} else {
				var curRamCap = Math.max(4096, Number((st.ram_spool && st.ram_spool.ram_max_entries) || 4096));
				storageControls.push(E('div', { style: 'display:flex;flex-wrap:wrap;gap:8px;align-items:center' }, [
					qos.badge(_('No USB Controller Detected'), 'info'),
					E('strong', { style: 'font-size:12.5px' }, [_('Hardware-Adaptive Mode: RAM Buffer (%d events · Zero Flash Wear)').format(curRamCap)])
				]));
				storageControls.push(E('p', { class: 'aq-note', style: 'margin:0' }, [
					_('This router hardware does not expose a USB host port. Audit logs stay strictly in RAM to protect internal flash longevity — adjust buffer capacity or schedule compressed NAS archival below.')
				]));
			}

			var saveBtn = (canWrite && dpiAvailCfg) ? E('button', {
				type: 'button',
				class: 'btn cbi-button cbi-button-apply aq-btn-sm',
				disabled: state.savingCfg ? 'disabled' : null,
				click: function() {
					state.savingCfg = true;
					renderConfigCard();
					callAuditSaveConfig(
						draft.enabled,
						draft.quic_sni,
						draft.dns_audit,
						sto.has_usb_host ? draft.storage_mode : 'ram',
						sto.has_usb_host && draft.storage_mode === 'usb' ? draft.usb_path : '',
						draft.retain_days
					).then(function(res) {
						state.savingCfg = false;
						if (!res || !res.ok) {
							ui.addNotification(null, E('p', {}, [_('Failed to save audit settings: %s').format((res && res.error) ? _(res.error) : _('unknown error'))]), 'error');
							renderConfigCard();
							return;
						}
						state.cfgDirty = false;
						ui.addNotification(null, E('p', {}, [_('Hardware behavior audit settings saved and applied with zero connection drops.')]), 'info');
						if (lastRefresh) lastRefresh();
					}).catch(function(err) {
						state.savingCfg = false;
						ui.addNotification(null, E('p', {}, [_('Save failed: %s').format(err && err.message ? err.message : String(err))]), 'error');
						renderConfigCard();
					});
				}
			}, [state.savingCfg ? _('Saving…') : _('Save & Apply Audit Settings')]) : null;

			var clearMibBtn = canWrite ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				click: function() {
					callAuditClear('mib').then(function(res) {
						if (res && res.ok === false) {
							ui.addNotification(null, E('p', {}, [_('Clear failed: %s').format(res.error ? _(res.error) : _('unknown error'))]), 'error');
							return;
						}
						state.history = [];
						ui.addNotification(null, E('p', {}, [_('Group meter traffic counters cleared.')]), 'info');
						if (lastRefresh) lastRefresh();
					}).catch(function(err) {
						ui.addNotification(null, E('p', {}, [_('Clear failed: %s').format(err && err.message ? err.message : String(err))]), 'error');
					});
				}
			}, [_('Clear Meter Counters')]) : null;

			var clearLogBtn = canWrite ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				disabled: !dpiAvailCfg ? 'disabled' : null,
				click: function() {
					callAuditClear('log').then(function(res) {
						if (res && res.ok === false) {
							ui.addNotification(null, E('p', {}, [_('Clear failed: %s').format(res.error ? _(res.error) : _('unknown error'))]), 'error');
							return;
						}
						ui.addNotification(null, E('p', {}, [_('Behavior audit ring buffer cleared.')]), 'info');
						if (lastRefresh) lastRefresh();
						if (state.tab === 'logs' || hasActiveFilters()) fetchEvents();
					}).catch(function(err) {
						ui.addNotification(null, E('p', {}, [_('Clear failed: %s').format(err && err.message ? err.message : String(err))]), 'error');
					});
				}
			}, [_('Clear Audit Log')]) : null;

			dom.content(cfgMount, [
				qos.card(
					_('Audit Engine & Hardware-Adaptive Storage Settings'),
					qos.badge((dpiAvailCfg && draft.enabled) ? _('Independent Service') : _('Disabled'), (dpiAvailCfg && draft.enabled) ? 'good' : 'warn'),
					[
						E('div', { class: 'aq-audit-cfg-grid' }, [
							makeToggle('enabled', _('Enable Network Behavior Audit'),
								_('Activates kmod-airoha-dpi group traffic counting and kernel TLS/HTTP/QUIC behavior ring. Runs independently even when QoS shaping is disabled.')),
							makeToggle('quic_sni', _('QUIC (HTTP/3) (HTTP/3 UDP/443) Initial SNI'),
								_('Decrypts RFC 9001 Initial ClientHello SNI using ARMv8 AES/SHA256 crypto extensions for YouTube, Bilibili, Douyin, and Chrome HTTP/3 traffic.')),
							makeToggle('dns_audit', _('Audit DNS Queries (UDP/53, 60s Dedup)'),
								_('Optionally logs deduplicated LAN DNS domain lookups into the behavior ring (useful for non-TLS/DoH clients).'))
						]),
						E('div', { class: 'aq-storage-box' }, storageControls),
						E('div', { class: 'aq-actions-row' }, [saveBtn, clearMibBtn, clearLogBtn])
					]
				)
			]);
		}

		dom.content(liveMount, [kpiMount, tabBarMount, filterBarMount, tabBodyMount, cfgMount, nasExp.node, exporter.node]);

		function onStatusUpdate(next, prev) {
			if (!next) return;
			computeRates(next, prev || state.status);
			state.prevStatus = state.status;
			state.status = next;
			if (!hasActiveFilters() && Array.isArray(next.log_device_groups)) {
				state.eventsDevices = next.log_device_groups;
				if (next.ring_summary && next.ring_summary.total_in_ring != null) {
					state.eventsRingCount = Number(next.ring_summary.total_in_ring || 0);
					if (!state.filterDev)
						state.eventsTotal = state.eventsRingCount;
				}
			}
			syncDraftFromStatus(next);
			nasExp.refresh(next);
			exporter.refresh(next);
			renderKpis();
			renderTabBar();
			renderFilterBar();
			if (state.tab === 'visual' || state.tab === 'ranking' || state.tab === 'devices')
				renderTabBody();
			if (state.tab === 'visual' && hasActiveFilters() && !state.eventsLoading)
				fetchEvents();
			if (!state.cfgDirty)
				renderConfigCard();
			refreshNpuBadge();
		}

		renderKpis();
		renderTabBar();
		renderFilterBar();
		renderTabBody();
		renderConfigCard();

		return qos.setupLivePage(
			_('Network Behavior Audit'),
			_('Airoha AN7581 per-category/app traffic auditing (/proc/airoha_dpi/group_stats) paired with first-packet TLS SNI, QUIC (HTTP/3), HTTP Host, and optional DNS behavior logging.'),
			liveMount,
			onStatusUpdate,
			null,
			{
				interval: 4,
				skipInitialFetch: true,
				fetcher: callAuditStatus,
				hideApply: true,
				eyebrow: _('Airoha AN7581 DPI Audit · kmod-airoha-dpi Group Stats + QUIC/TLS First-Packet DPI'),
				extraControls: [
					function() { return npuBadgeMount; },
					function(refreshFn) {
						lastRefresh = refreshFn;
						return E('button', {
							type: 'button',
							class: 'btn cbi-button',
							click: function() {
								refreshFn();
								if (state.tab === 'logs' || hasActiveFilters())
									fetchEvents();
							}
						}, [_('Refresh Now')]);
					}
				]
			}
		);
	}
});
