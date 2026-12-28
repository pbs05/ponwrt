// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require view';
'require dom';
'require rpc';
'require ui';
'require airoha-qos.common as q';

function hDecl(method, params) {
	var spec = { object: 'luci.airoha-qos', method: method, expect: { '': {} }, reject: true };
	if (params) spec.params = params;
	return rpc.declare(spec);
}

var callHostStatus = (q && typeof q.callHostStatus === 'function')
	? q.callHostStatus : hDecl('host_status');
var callHostSave = hDecl('host_save', [
	'id', 'enabled', 'name', 'mac', 'action', 'ingress_kbps', 'egress_kbps',
	'schedule_enabled', 'schedule_days', 'schedule_start', 'schedule_end'
]);
var callHostToggle = (q && typeof q.callHostToggle === 'function')
	? q.callHostToggle : hDecl('host_toggle', ['id', 'enabled']);
var callHostDelete = (q && typeof q.callHostDelete === 'function')
	? q.callHostDelete : hDecl('host_delete', ['id']);
var callHostClearCounters = (q && typeof q.callHostClearCounters === 'function')
	? q.callHostClearCounters : hDecl('host_clear_counters', ['mac']);
var callSetQosEnabled = (q && typeof q.callSetQosEnabled === 'function')
	? q.callSetQosEnabled : hDecl('set_qos_enabled', ['enabled']);

var HOST_QUICK_PRESETS = [
	{
		icon: 'moon',
		btnLabel: 'Night Silent Blackhole (22:00–07:00)',
		action: 'block',
		schedule_enabled: true,
		schedule_days: '1,2,3,4,5,6,7',
		schedule_start: '22:00',
		schedule_end: '07:00'
	},
	{
		icon: 'ban',
		btnLabel: 'Immediate Silent Blackhole (24/7)',
		action: 'block',
		schedule_enabled: false
	},
	{
		icon: 'phone',
		btnLabel: 'Mobile / TV Cap (20M / 50M)',
		action: 'limit',
		ingress_kbps: 20000,
		egress_kbps: 50000,
		schedule_enabled: false
	},
	{
		icon: 'laptop',
		btnLabel: 'PC / NAS Cap (100M / 300M)',
		action: 'limit',
		ingress_kbps: 100000,
		egress_kbps: 300000,
		schedule_enabled: false
	},
	{
		icon: 'chart',
		btnLabel: 'Traffic Monitor Only (Unlimited)',
		action: 'limit',
		ingress_kbps: 0,
		egress_kbps: 0,
		schedule_enabled: false
	}
];

function fmtKbpsCompact(kbps) {
	var n = Number(kbps || 0);
	if (!isFinite(n) || n <= 0) return '';
	if (n >= 1000000) return (n / 1000000).toFixed(2).replace(/\.?0+$/, '') + ' Gbps';
	if (n >= 1000) return (n / 1000).toFixed(2).replace(/\.?0+$/, '') + ' Mbps';
	return Math.round(n) + ' kbps';
}

function computeRates(next, prev) {
	var out = {};
	if (!next || !prev || !next.hostpol || !prev.hostpol)
		return out;
	var dtMs = Number(next.uptime_ms || 0) - Number(prev.uptime_ms || 0);
	if (!isFinite(dtMs) || dtMs < 500 || dtMs > 60000)
		dtMs = (Number(next.queried_at || 0) - Number(prev.queried_at || 0)) * 1000;
	if (!isFinite(dtMs) || dtMs < 500 || dtMs > 60000)
		return out;

	var prevMap = {};
	(prev.hostpol.items || []).forEach(function(item) {
		prevMap[item.mac] = item;
	});

	(next.hostpol.items || []).forEach(function(item) {
		var old = prevMap[item.mac];
		if (!old)
			return;
		var dRx = Math.max(0, Number(item.ingress_bytes != null ? item.ingress_bytes : (item.rx_bytes || 0)) - Number(old.ingress_bytes != null ? old.ingress_bytes : (old.rx_bytes || 0)));
		var dTx = Math.max(0, Number(item.egress_bytes != null ? item.egress_bytes : (item.tx_bytes || 0)) - Number(old.egress_bytes != null ? old.egress_bytes : (old.tx_bytes || 0)));
		out[item.mac] = {
			in_bps: (dRx * 8000) / dtMs,
			out_bps: (dTx * 8000) / dtMs
		};
	});
	return out;
}

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	load: function() {
		return Promise.all([
			callHostStatus().catch(function() { return null; }),
			q.callHostHints().catch(function() { return {}; })
		]);
	},

	render: function(loaded) {
		var initData = (loaded && loaded[0]) || {};
		var hints = q.normalizeHints(loaded ? loaded[1] : {});
		var hintMacs = Object.keys(hints).sort();

		var state = {
			data: initData,
			prevData: null,
			rates: {},
			togglingGlobal: false
		};
		var canWrite = L.hasViewPermission();
		var liveMount = E('div');
		var triggerRefresh = null;

		function openHostModal(initial, isEdit) {
			if (!canWrite) return;
			var draft = {
				id: isEdit ? String((initial && initial.id) || '') : '',
				enabled: initial && initial.enabled !== false,
				action: (initial && initial.action === 'block') ? 'block' : 'limit',
				name: String((initial && initial.name) || ''),
				mac: String((initial && initial.mac) || '').toLowerCase(),
				ul_mbps: (initial && Number(initial.ingress_kbps || 0) > 0) ? String(Number((Number(initial.ingress_kbps) / 1000).toFixed(3))) : '0',
				dl_mbps: (initial && Number(initial.egress_kbps || 0) > 0) ? String(Number((Number(initial.egress_kbps) / 1000).toFixed(3))) : '0',
				schedule_enabled: !!(initial && initial.schedule_enabled),
				schedule_days: String((initial && initial.schedule_days) || '1,2,3,4,5,6,7'),
				schedule_start: String((initial && initial.schedule_start) || '22:00'),
				schedule_end: String((initial && initial.schedule_end) || '07:00'),
				saving: false,
				error: ''
			};

			var modalBody = E('div', { class: 'aq-cat-modal aq-applim-modal' });

			function renderModalBody() {
				var isBlk = (draft.action === 'block');

				var actionBtns = [
					E('button', {
						type: 'button',
						class: 'aq-applim-action-btn' + (!isBlk ? ' is-limit-active' : ''),
						click: function() {
							draft.action = 'limit';
							draft.error = '';
							renderModalBody();
						}
					}, [q.icon('bolt', 13), _('DPI Host Rate Limit / Monitor')]),
					E('button', {
						type: 'button',
						class: 'aq-applim-action-btn' + (isBlk ? ' is-block-active' : ''),
						click: function() {
							draft.action = 'block';
							draft.error = '';
							renderModalBody();
						}
					}, [q.icon('ban', 13), _('Silent Blacklist (Drop All Packets)')])
				];

				var devSel = E('select', {
					change: function(ev) {
						var m = ev.target.value;
						if (!m) return;
						draft.mac = m;
						var h = hints[m];
						if (h && h.name && !draft.name.trim())
							draft.name = h.name;
						renderModalBody();
					}
				}, [E('option', { value: '' }, [_('— Pick an online LAN device (optional) —')])].concat(hintMacs.map(function(m) {
					return E('option', {
						value: m,
						selected: draft.mac === m ? 'selected' : null
					}, [hints[m].label]);
				})));

				var macInp = E('input', {
					type: 'text',
					value: draft.mac,
					placeholder: 'aa:bb:cc:dd:ee:ff',
					spellcheck: 'false',
					input: function(ev) { draft.mac = ev.target.value.trim().toLowerCase(); }
				});

				var nameInp = E('input', {
					type: 'text',
					maxlength: '48',
					value: draft.name,
					placeholder: _('e.g., Living Room TV / Kid iPad / Study PC'),
					input: function(ev) { draft.name = ev.target.value; }
				});

				/* Rate controls (when action === 'limit') */
				var ulPillSpecs = [0, 10, 20, 30, 50, 100, 300, 500, 1000];
				var dlPillSpecs = [0, 20, 50, 100, 200, 300, 500, 1000];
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
					placeholder: _('0 = unlimited (stats only)'),
					input: function(ev) { draft.ul_mbps = ev.target.value; syncPills(ulPresets, ulPillSpecs, draft.ul_mbps); }
				});
				var dlInp = E('input', {
					type: 'number', min: '0', max: '32767', step: 'any',
					value: draft.dl_mbps,
					placeholder: _('0 = unlimited (stats only)'),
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

				var actionSection = isBlk
					? E('div', { class: 'aq-applim-block-note' }, [
						E('strong', {}, [_('Silent Packet Blackhole (No Disconnect / No Reject): ')]),
						_('Keeps the device associated on Wi-Fi/Ethernet with its DHCP lease intact and never sends TCP RST or ICMP Reject. All upload and download data packets (IPv4/IPv6, DNS, transparent proxy, and existing hardware-offloaded flows) are silently dropped in both directions without consuming host rate-limiter slots. Caution: do not block your own management device.')
					])
					: E('div', {}, [
						E('div', { class: 'aq-applim-rate-grid' }, [
							E('div', { class: 'aq-cat-field' }, [
								E('label', {}, [_('Upload Limit (Mbps) · 0 = Unlimited (Stats Only)')]),
								ulInp,
								E('div', { class: 'aq-applim-pills' }, ulPresets)
							]),
							E('div', { class: 'aq-cat-field' }, [
								E('label', {}, [_('Download Limit (Mbps) · 0 = Unlimited (Stats Only)')]),
								dlInp,
								E('div', { class: 'aq-applim-pills' }, dlPresets)
							])
						]),
						E('div', { class: 'aq-applim-hint', style: 'margin-top:8px' }, [
							_('Enforced by the kmod-airoha-dpi host limiter (/proc/airoha_dpi/host_limits). Setting 0/0 monitors live speed and cumulative bytes without enforcing a speed cap.')
						])
					]);

				var errBox = draft.error ? E('div', { class: 'aq-cat-result is-error' }, [draft.error]) : null;

				var saveBtn = E('button', {
					type: 'button',
					class: 'btn cbi-button ' + (isBlk ? 'cbi-button-remove' : 'cbi-button-apply'),
					disabled: draft.saving ? 'disabled' : null,
					click: function() {
						if (draft.saving) return;
						var macCheck = q.validUnicastMac(draft.mac);
						if (macCheck !== true) {
							draft.error = macCheck;
							renderModalBody();
							return;
						}
						var schedErr = q.validateScheduleDraft(draft);
						if (schedErr !== true) {
							draft.error = schedErr;
							renderModalBody();
							return;
						}
						var ulK = isBlk ? 0 : Math.max(0, Math.min(32767999, Math.round((parseFloat(draft.ul_mbps) || 0) * 1000)));
						var dlK = isBlk ? 0 : Math.max(0, Math.min(32767999, Math.round((parseFloat(draft.dl_mbps) || 0) * 1000)));

						draft.saving = true;
						draft.error = '';
						renderModalBody();

						callHostSave(
							draft.id,
							draft.enabled,
							draft.name.trim(),
							draft.mac.trim().toLowerCase(),
							draft.action,
							ulK,
							dlK,
							draft.schedule_enabled,
							draft.schedule_days,
							draft.schedule_start,
							draft.schedule_end
						).then(function(res) {
							draft.saving = false;
							if (!res || !res.ok) {
								draft.error = (res && res.error) ? _(res.error) : _('Failed to save device rule');
								renderModalBody();
								return;
							}
							ui.hideModal();
							var msg;
							if (res.schedule_enabled && !res.schedule_active) {
								msg = _('Scheduled device rule saved (%s–%s); currently waiting for active time window.').format(draft.schedule_start, draft.schedule_end);
							} else if (res.action === 'block') {
								msg = _('Silent packet blackhole activated for %s and existing offloaded flows flushed.').format(res.mac);
							} else {
								msg = _('Per-device hardware rate limit applied immediately for %s.').format(res.mac);
							}
							ui.addNotification(null, E('p', {}, [msg]), 'info');
							if (triggerRefresh) triggerRefresh();
						}).catch(function(err) {
							draft.saving = false;
							draft.error = _('Save failed: %s').format(err && err.message ? err.message : String(err));
							renderModalBody();
						});
					}
				}, [draft.saving ? _('Applying…') : (isBlk ? _('Save & Silent Drop') : _('Save & Apply'))]);

				dom.content(modalBody, [
					E('div', { class: 'aq-cat-field' }, [
						E('label', {}, [_('Policy Action')]),
						E('div', { class: 'aq-applim-action-row' }, actionBtns)
					]),
					E('div', { class: 'aq-cat-field' }, [
						E('label', {}, [_('Select Online LAN Device')]),
						devSel
					]),
					E('div', { class: 'aq-applim-rate-grid' }, [
						E('div', { class: 'aq-cat-field' }, [
							E('label', {}, [_('Device MAC Address')]),
							macInp
						]),
						E('div', { class: 'aq-cat-field' }, [
							E('label', {}, [_('Device Remark Name (Optional)')]),
							nameInp
						])
					]),
					actionSection,
					q.renderScheduleEditor(draft, renderModalBody),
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
					? (initBlk ? _('Edit Device Silent-Blackhole Rule') : _('Edit Per-Device Rate Limit'))
					: (initBlk ? _('Silent-Block Device (Drop All Packets)') : _('Add Per-Device Hardware Rate Limit')),
				[modalBody]
			);
		}

		function renderLive() {
			var d = state.data || {};
			var hp = d.hostpol || {};
			var ppe = d.ppe || {};
			var rules = d.rules || [];
			var qosEnabled = (d.qos_enabled !== false);

			var activeLimitCnt = 0;
			var activeBlockCnt = 0;
			var waitingSchedCnt = 0;
			rules.forEach(function(r) {
				if (r.enabled) {
					if (r.schedule_enabled && !r.schedule_active)
						waitingSchedCnt++;
					else if (r.action === 'block')
						activeBlockCnt++;
					else
						activeLimitCnt++;
				}
			});

			var qosPausedBanner = !qosEnabled ? E('div', { class: 'aq-cat-result is-error', style: 'margin-bottom:14px;display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap' }, [
				E('div', {}, [
					E('strong', {}, [_('Master QoS Service is Disabled: ')]),
					_('All per-device hardware rate limits and silent-block blackholes are paused while Master Smart SQM is off.')
				]),
				canWrite ? E('button', {
					type: 'button',
					class: 'btn cbi-button cbi-button-apply aq-btn-sm',
					disabled: state.togglingGlobal ? 'disabled' : null,
					click: function() {
						state.togglingGlobal = true;
						renderLive();
						callSetQosEnabled(true).then(function() {
							state.togglingGlobal = false;
							if (triggerRefresh) triggerRefresh();
						}).catch(function(err) {
							state.togglingGlobal = false;
							ui.addNotification(null, E('p', {}, [err.message || String(err)]), 'error');
							renderLive();
						});
					}
				}, [_('Enable Master QoS')]) : null
			]) : null;

			/* KPI Row */
			var k1 = q.card(_('Active Device Limits & Blacklist'),
				hp.available ? q.badge(_('DPI Limiter Ready'), 'good') : q.badge(_('Driver Not Ready'), 'danger'),
				[
					E('div', { class: 'aq-kpi' }, [
						_('%d limited · %d blocked (%d total)').format(activeLimitCnt, activeBlockCnt, rules.length)
					]),
					E('p', { class: 'aq-note' }, [
						_('DPI host limiter: %d / %d devices').format(hp.entries_used || 0, hp.entries_max || 128)
						+ (d.router_time && d.router_time.text ? (' · ' + _('Router time: %s').format(d.router_time.text)) : '')
						+ (waitingSchedCnt > 0 ? (' · ' + _('%d waiting schedule').format(waitingSchedCnt)) : '')
					])
				]);

			var maxSlots = hp.entries_max || 128;
			var usedSlots = hp.entries_used || 0;
			var k2 = q.card(_('Active Host Limit Slots'),
				q.badge(_('%d bidirectional slots').format(maxSlots), usedSlots >= (maxSlots - 16) ? 'warn' : 'good'),
				[
					E('div', { class: 'aq-kpi' }, [
						_('%d / %d used').format(usedSlots, maxSlots)
					]),
					q.meterBar(usedSlots, maxSlots),
					E('p', { class: 'aq-note' }, [
						_('Each rate-limited LAN device occupies 1 bidirectional kmod-airoha-dpi slot (UL + DL combined). Monitor-only (0/0), silent blacklist, and inactive scheduled rules occupy 0 slots.')
					])
				]);

			var clearAllBtn = (canWrite && (rules.length > 0 || (hp.items || []).length > 0)) ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				click: function() {
					callHostClearCounters('').then(function(res) {
						if (res && res.ok === false) {
							ui.addNotification(null, E('p', {}, [_('Clear failed: %s').format(res.error || '')]), 'error');
							return;
						}
						ui.addNotification(null, E('p', {}, [_('Cleared cumulative traffic and silent-drop counters for all devices.')]), 'info');
						if (triggerRefresh) triggerRefresh();
					}).catch(function(err) {
						ui.addNotification(null, E('p', {}, [_('Clear failed: %s').format(err.message || String(err))]), 'error');
					});
				}
			}, [_('Clear Counters')]) : null;

			var k3 = q.card(_('Silent Drops & PPE2 Flows'), clearAllBtn || q.badge(_('kmod-airoha-dpi'), (hp.entries_used || 0) > 0 ? 'good' : ''), [
				E('div', { class: 'aq-kpi' }, [
					_('%d pkts dropped (%s)').format(Number(d.blocked_pkts_total || 0), q.formatBytes(d.blocked_bytes_total || 0))
				]),
				E('p', { class: 'aq-note' }, [
					_('PPE2 offloaded flows: %d · DPI rate-limited devices: %d (bypass PPE2 cleanly for IPv4/IPv6)').format(
						(ppe && ppe.entries) || 0, hp.entries_used || 0
					)
				])
			]);

			/* Quick Presets + Add / Block Card */
			var presetBtns = HOST_QUICK_PRESETS.map(function(p) {
				return E('button', {
					type: 'button',
					class: 'btn cbi-button aq-btn-sm',
					click: function() { openHostModal(p, false); }
				}, [q.icon(p.icon, 13), _(p.btnLabel)]);
			});

			var headerActs = canWrite ? E('div', { style: 'display:flex;gap:8px;flex-wrap:wrap' }, [
				E('button', {
					type: 'button',
					class: 'btn cbi-button cbi-button-remove aq-btn-sm',
					click: function() { openHostModal({ action: 'block' }, false); }
				}, [q.icon('ban', 13), _('+ Block Device (Silent Drop)')]),
				E('button', {
					type: 'button',
					class: 'btn cbi-button cbi-button-apply aq-btn-sm',
					click: function() { openHostModal({ action: 'limit', ingress_kbps: 20000, egress_kbps: 50000 }, false); }
				}, [_('+ Add Device Rate Limit')])
			]) : null;

			var presetCard = canWrite ? q.card(_('Quick Per-Device Rate-Limit & Silent-Blackhole Presets'), headerActs, [
				E('div', { class: 'aq-applim-presets' }, presetBtns),
				E('p', { class: 'aq-note', style: 'margin:8px 0 0' }, [
					_('Pick a preset or click "+ Block Device (Silent Drop)" to silently drop all packets for a LAN MAC (with optional weekly/overnight schedule) without kicking it off Wi-Fi or sending TCP RST/ICMP Reject.')
				])
			]) : null;

			/* Rules Table */
			var rows = rules.map(function(r) {
				var mac = String(r.mac || '').toLowerCase();
				var isBlk = (r.action === 'block');
				var isWaitingSched = !!(r.enabled && r.schedule_enabled && !r.schedule_active);
				var hint = hints[mac];
				var label = r.name || (hint && hint.name) || _('Unnamed Device');
				var ipText = (hint && hint.ips && hint.ips.length) ? hint.ips[0] : '';
				var rt = state.rates[mac] || {};
				var ulText = fmtKbpsCompact(r.ingress_kbps);
				var dlText = fmtKbpsCompact(r.egress_kbps);

				var toggleCb = E('input', {
					type: 'checkbox',
					checked: r.enabled ? 'checked' : null,
					disabled: !canWrite ? 'disabled' : null,
					change: function(ev) {
						var want = !!ev.target.checked;
						toggleCb.disabled = true;
						callHostToggle(r.id, want).then(function(res) {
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

				var engineEl;
				if (!r.enabled) {
					engineEl = E('span', { class: 'aq-note', style: 'margin:0' }, [_('Disabled')]);
				} else if (isWaitingSched) {
					engineEl = E('div', { class: 'aq-mono' }, [
						E('span', { class: 'aq-sched-tag is-waiting' }, [q.icon('pause', 12), _('Waiting Schedule')]),
						E('div', { class: 'aq-note', style: 'margin:2px 0 0;font-size:11px' }, [_('0 limiters used')])
					]);
				} else if (isBlk) {
					engineEl = E('div', { class: 'aq-mono' }, [
						E('span', { class: 'aq-block-tag' }, [q.icon('ban', 12), _('Silent Drop')]),
						E('div', { class: 'aq-note', style: 'margin:2px 0 0;font-size:11px' }, [
							d.mac_block_supported ? _('Pre + Bridge + DPI') : _('Pre + Bridge')
						])
					]);
				} else if (r.hw_active) {
					var inMode = (r.ingress_kbps || 0) > 0 ? _('Limited') : _('Stats only');
					var outMode = (r.egress_kbps || 0) > 0 ? _('Limited') : _('Stats only');
					engineEl = E('div', { class: 'aq-mono' }, [
						E('strong', {}, ['kmod-airoha-dpi']),
						r.idx >= 0
							? E('div', { class: 'aq-note', style: 'margin:2px 0 0;font-size:11px' }, [
								_('Slot #%d · UL %s / DL %s').format(r.idx, inMode, outMode)
							])
							: null
					]);
				} else {
					engineEl = E('span', { class: 'aq-note', style: 'margin:0' }, [qosEnabled ? _('Waiting Apply') : _('Paused')]);
				}

				var trafficCell;
				if (isBlk) {
					var bPkts = Number(r.blocked_pkts || 0);
					var bBytes = Number(r.blocked_bytes || 0);
					trafficCell = E('td', { class: 'aq-mono' }, [
						bPkts > 0
							? E('div', {}, [
								E('div', { class: 'aq-applim-drop' }, [_('Silent dropped: %d pkts (%s)').format(bPkts, q.formatBytes(bBytes))]),
								E('div', { class: 'aq-note', style: 'margin:2px 0 0;font-size:11px' }, [
									'↑' + (r.blocked_rx_pkts || 0) + ' / ↓' + ((r.blocked_tx_pkts || 0) + (r.blocked_dpi_pkts || 0))
								])
							])
							: E('span', { class: 'aq-note', style: 'margin:0' }, [_('0 pkts dropped')])
					]);
				} else {
					var inBytes = Number(r.ingress_bytes != null ? r.ingress_bytes : (r.rx_bytes || 0));
					var outBytes = Number(r.egress_bytes != null ? r.egress_bytes : (r.tx_bytes || 0));
					var inDrops = Number(r.ingress_drops || 0);
					var outDrops = Number(r.egress_drops || 0);
					var totDrops = inDrops + outDrops;
					trafficCell = E('td', { class: 'aq-mono' }, [
						E('div', {}, ['↑ ' + q.formatBytes(inBytes) + ' / ↓ ' + q.formatBytes(outBytes)]),
						totDrops > 0
							? E('div', { class: 'aq-applim-drop' }, [_('Meter dropped: %d pkts (↑%d / ↓%d)').format(totDrops, inDrops, outDrops)])
							: null
					]);
				}

				return E('tr', { style: (r.enabled && !isWaitingSched) ? '' : 'opacity:0.65' }, [
					E('td', { style: 'text-align:center' }, [toggleCb]),
					E('td', { class: 'aq-wrap' }, [
						E('div', { style: 'display:flex;align-items:center;gap:6px;flex-wrap:wrap' }, [
							E('strong', {}, [label]),
							isBlk ? E('span', { class: 'aq-block-tag' }, [q.icon('ban', 12), _('Silent Drop')]) : null,
							q.scheduleBadge(r)
						]),
						E('div', { class: 'aq-note aq-mono', style: 'margin:3px 0 0' }, [
							mac + (ipText ? (' · ' + ipText) : '')
						])
					]),
					E('td', {}, [engineEl]),
					E('td', { class: 'aq-mono' }, [
						isBlk
							? E('span', { class: 'aq-block-tag' }, [_('Drop All')])
							: (ulText ? E('span', { class: 'aq-limit-tag' }, ['↑ ' + ulText]) : E('span', { class: 'aq-note', style: 'margin:0' }, [_('Unlimited')]))
					]),
					E('td', { class: 'aq-mono' }, [
						isBlk
							? E('span', { class: 'aq-block-tag' }, [_('Drop All')])
							: (dlText ? E('span', { class: 'aq-limit-tag' }, ['↓ ' + dlText]) : E('span', { class: 'aq-note', style: 'margin:0' }, [_('Unlimited')]))
					]),
					E('td', { class: 'aq-mono' }, [
						isBlk
							? E('span', { class: 'aq-note', style: 'margin:0' }, ['—'])
							: E('div', {}, [
								E('div', { style: (rt.in_bps || 0) > 0 ? 'color:var(--aq-accent);font-weight:600' : 'color:var(--aq-muted)' }, ['↑ ' + q.formatBps(rt.in_bps || 0)]),
								E('div', { style: (rt.out_bps || 0) > 0 ? 'color:var(--aq-good);font-weight:600' : 'color:var(--aq-muted)' }, ['↓ ' + q.formatBps(rt.out_bps || 0)])
							])
					]),
					trafficCell,
					canWrite ? E('td', {}, [
						E('div', { style: 'display:flex;gap:6px;flex-wrap:wrap' }, [
							E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm',
								click: function() { openHostModal(r, true); }
							}, [_('Edit')]),
							E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm',
								click: function() {
									callHostClearCounters(mac).then(function() {
										ui.addNotification(null, E('p', {}, [_('Cleared counters for device %s.').format(mac)]), 'info');
										if (triggerRefresh) triggerRefresh();
									}).catch(function(err) {
										ui.addNotification(null, E('p', {}, [_('Clear failed: %s').format(err.message || String(err))]), 'error');
									});
								}
							}, [_('Clear')]),
							E('button', {
								type: 'button',
								class: 'btn cbi-button cbi-button-remove aq-btn-sm',
								click: function() {
									var msg = isBlk
										? _('Remove silent-block rule for "%s" (%s) and restore network access?').format(label, mac)
										: _('Delete rate limit for "%s" (%s)?').format(label, mac);
									if (!window.confirm(msg))
										return;
									callHostDelete(r.id).then(function(res) {
										if (!res || !res.ok) {
											ui.addNotification(null, E('p', {}, [_('Delete failed: %s').format((res && res.error) || '')]), 'error');
											return;
										}
										ui.addNotification(null, E('p', {}, [
											isBlk
												? _('Removed silent-block rule for %s and restored access.').format(mac)
												: _('Removed rate limit for %s.').format(mac)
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
						_('No per-device rate-limit or silent-block rules configured yet. Click "+ Block Device (Silent Drop)" to blackhole a LAN device, or "+ Add Device Rate Limit" for per-MAC bandwidth capping.')
					])
				]));
			}

			var masterToggleBtn = canWrite ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				disabled: state.togglingGlobal ? 'disabled' : null,
				click: function() {
					var want = !qosEnabled;
					if (!want && !window.confirm(_('Disable Master Smart SQM service? All hardware rate limits and silent-block rules will pause.')))
						return;
					state.togglingGlobal = true;
					renderLive();
					callSetQosEnabled(want).then(function() {
						state.togglingGlobal = false;
						if (triggerRefresh) triggerRefresh();
					}).catch(function(err) {
						state.togglingGlobal = false;
						ui.addNotification(null, E('p', {}, [err.message || String(err)]), 'error');
						renderLive();
					});
				}
			}, [qosEnabled ? _('Master QoS: On') : _('Master QoS: Off')]) : null;

			var tableCard = q.card(_('Per-Device Rate-Limit & Silent-Blackhole Rules'),
				E('div', { style: 'display:flex;align-items:center;gap:8px;flex-wrap:wrap' }, [
					q.badge(_('%d rules').format(rules.length), (activeLimitCnt > 0 || activeBlockCnt > 0) ? 'good' : ''),
					masterToggleBtn
				]),
				[
					E('div', { class: 'aq-table-wrap' }, [
						E('table', { class: 'aq-table' }, [
							E('thead', {}, [
								E('tr', {}, [
									E('th', { style: 'width:48px;text-align:center' }, [_('On')]),
									E('th', {}, [_('Device Name / MAC / Schedule')]),
									E('th', {}, [_('Engine / Mode')]),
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
				qosPausedBanner,
				q.guideCard(_('How to Use (Per-Device Rate Limiting, Silent Blacklist & Schedules)'), [
					_('1. Rate Limit / Monitor: Click "+ Add Device Rate Limit" to cap a LAN MAC\'s upload/download speed via kmod-airoha-dpi (/proc/airoha_dpi/host_limits); set 0/0 for unlimited traffic monitoring only.'),
					_('2. Silent Packet Blackhole: Click "+ Block Device (Silent Drop)" to keep the device connected to Wi-Fi/LAN (ARP/DHCP/ND intact, zero TCP RST or ICMP Reject) while silently dropping 100% of its bidirectional traffic (including transparent proxy and active offloaded flows).'),
					_('3. Scheduled Windows: Both rate limits and silent-block rules support weekly schedules (including overnight ranges like 22:00–07:00). Outside the scheduled window, access/speed is restored automatically.')
				]),
				E('div', { class: 'aq-grid' }, [k1, k2, k3]),
				presetCard,
				tableCard
			]);
		}

		renderLive();

		var applimitLink = E('a', {
			href: L.url('admin/network/airoha_qos/applimit'),
			class: 'btn cbi-button aq-btn-sm',
			style: (initData && initData.dpi_available) ? '' : 'display:none'
		}, [_('App & Domain Limits ↗')]);

		var pageEl = q.setupLivePage(
			_('Per-Device Rate Limiting & Silent Blacklist'),
			_('Configure per-MAC kmod-airoha-dpi upload/download rate limits or silent packet-drop blackholes (keeps Wi-Fi/LAN link alive, drops all data packets) with optional weekly & overnight schedules.'),
			liveMount,
			function(next) {
				if (next && next.ok) {
					applimitLink.style.display = next.dpi_available ? '' : 'none';
					state.rates = computeRates(next, state.data);
					state.prevData = state.data;
					state.data = next;
					renderLive();
				}
			},
			null,
			{
				interval: 4,
				skipInitialFetch: true,
				fetcher: function() { return callHostStatus(); },
				extraControls: [
					function(refresh) {
						triggerRefresh = refresh;
						return applimitLink;
					}
				]
			}
		);
		var cssLink = document.getElementById('airoha-qos-css');
		var wantHref = L.resource('airoha-qos/common.css') + '?v=' + (q.CSS_VER || '20261222b');
		if (cssLink && cssLink.getAttribute('href') !== wantHref)
			cssLink.setAttribute('href', wantHref);
		return pageEl;
	}
});
