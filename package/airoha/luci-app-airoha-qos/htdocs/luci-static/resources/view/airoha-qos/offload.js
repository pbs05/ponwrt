// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require view';
'require dom';
'require airoha-qos.common as q';
'require airoha-qos.npu_hook as npuHook';

function fmtNum(n) {
	if (n == null || !isFinite(Number(n)))
		return '—';
	return Number(n).toLocaleString();
}

function featBadge(val) {
	if (val === true || val === 1 || val === 'on')
		return q.badge(_('On'), 'good');
	if (val === false || val === 0 || val === 'off')
		return q.badge(_('Off'), '');
	return q.badge(_('Unavailable'), 'warn');
}

function renderLiveOffload(container, data, onRefresh) {
	var txOffload = (data && data.tx_offload) || {};
	var ppe = (data && data.ppe) || txOffload.ppe || {};
	var fw4Off = (data && data.fw4_offload) || {};
	var ftRaw = (data && data.flowtables) != null ? data.flowtables : txOffload.fw4_offload;
	var ftObj = (ftRaw && typeof ftRaw === 'object') ? ftRaw : null;
	var ftOn = txOffload.flowtable != null ? !!txOffload.flowtable
		: (fw4Off.flowtable_ft != null ? !!fw4Off.flowtable_ft : (ftObj ? !!ftObj.ft : !!ftRaw));
	var fbOn = txOffload.bridge_flowtable != null ? !!txOffload.bridge_flowtable
		: (fw4Off.bridge_fb != null ? !!fw4Off.bridge_fb : (ftObj ? !!ftObj.fb : false));
	var fullconeOn = txOffload.fullcone != null ? !!txOffload.fullcone
		: (fw4Off.fullcone != null ? !!fw4Off.fullcone : (ftObj ? !!ftObj.fullcone : false));
	var wanDev = txOffload.wan_dev || fw4Off.wan_dev || '';
	var wanInFt = txOffload.wan_in_ft != null ? txOffload.wan_in_ft : fw4Off.wan_in_ft;

	var srcmacRaw = ppe.srcmac_entries != null ? ppe.srcmac_entries : txOffload.srcmac;
	var srcmacVal = (srcmacRaw && typeof srcmacRaw === 'object')
		? (srcmacRaw.entries != null ? srcmacRaw.entries : srcmacRaw.used)
		: srcmacRaw;

	var sramUsed = Number(ppe.sram_used != null ? ppe.sram_used : 0);
	var sramMax = Number(ppe.sram_entries != null ? ppe.sram_entries : (ppe.sram_max != null ? ppe.sram_max : (ppe.ppe2_present ? 16384 : 8192)));
	var dramUsed = Number(ppe.dram_used != null ? ppe.dram_used : 0);
	var dramMax = Number(ppe.dram_entries != null ? ppe.dram_entries : (ppe.dram_max != null ? ppe.dram_max : 16384));
	var ppeTotal = ppe.entries != null ? Number(ppe.entries) : (sramUsed + dramUsed);
	var ppeActive = !!ppe.available;
	var ppe1Text = ppe.ppe1_active === false ? _('Standby') : (ppeActive ? _('Active') : _('Standby'));
	var ppe2Text = ppe.ppe2_active === false ? _('Standby') : (ppeActive ? _('Active') : _('Standby'));
	var unbindAge = ppe.unbind_age != null ? ppe.unbind_age : (ppe.age != null ? ppe.age : null);
	var ppe10gMode = txOffload.lan_10g_ppe_mode;
	var ppe10gLabels = {
		0: _('QDMA0 DRAM (mode 0)'),
		1: _('QDMA0 SRAM FastPath (mode 1)'),
		2: _('Direct PSE→GDMA L2 (mode 2)'),
		3: _('Direct PSE→GDMA All (mode 3)')
	};
	var ppe10gText = (ppe10gMode != null && ppe10gLabels[ppe10gMode]) ? ppe10gLabels[ppe10gMode] : (ppe10gMode != null ? String(ppe10gMode) : null);

	var ppeCard = q.card(
		_('PPE2 Hardware Flow Table & fw4 Offload'),
		q.badge(ppeActive ? _('PPE1 / PPE2 Active') : _('Standby'), ppeActive ? 'good' : ''),
		[
			E('div', { class: 'aq-kpi' }, [
				_('%s entries').format(fmtNum(ppeTotal))
			]),
			q.meterBar(ppeTotal, Math.max(1, sramMax + dramMax), true),
			E('p', { class: 'aq-note' }, [
				_('PPE1: %s · PPE2: %s · SRAM %s / %s · DRAM %s / %s').format(
					ppe1Text, ppe2Text,
					fmtNum(sramUsed), fmtNum(sramMax),
					fmtNum(dramUsed), fmtNum(dramMax)
				)
			]),
			E('p', { class: 'aq-note' }, [
				_('fw4 ft: %s · bridge fb: %s · FullCone: %s · Unbind age: %s · SRCMAC: %s').format(
					ftOn ? _('On') : _('Off'),
					fbOn ? _('On') : _('Off'),
					fullconeOn ? _('On') : _('Off'),
					unbindAge != null ? (String(unbindAge) + 's') : '—',
					srcmacVal != null ? fmtNum(srcmacVal) : '—'
				) + (ppe10gText ? (' · 10G LAN PPE: ' + ppe10gText) : '')
			]),
			(wanDev && wanInFt === false) ? E('div', { class: 'aq-notice', style: 'margin:8px 0 0' }, [
				q.badge(_('WAN Not in Flowtable'), 'warn'),
				' ',
				_('Active WAN device %s is missing from fw4 flowtable ft — check firewall wan zone assignment.').format(wanDev)
			]) : null,
			E('div', { class: 'aq-actions-row' }, [
				E('a', { href: L.url('admin/network/firewall'), class: 'btn cbi-button aq-btn-sm' }, [_('Firewall')]),
				E('a', { href: L.url('admin/onu/iptv'), class: 'btn cbi-button aq-btn-sm' }, [_('IPTV')]),
				E('a', { href: L.url('admin/network/airoha_accel/crypto'), class: 'btn cbi-button aq-btn-sm' }, [_('Crypto, VPN & TRNG')]),
				E('a', { href: L.url('admin/network/airoha_accel/pipeline'), class: 'btn cbi-button aq-btn-sm' }, [_('Hardware Pipeline')])
			])
		]
	);

	var nic = txOffload.nic || txOffload.nic_features || null;
	var nicSrc = nic || txOffload;
	var nicDev = (nic && nic.device) || txOffload.device || 'eth0';
	var nicRows = [
		[ _('RX Checksum Offload'), 'rx_csum', nicSrc.rx_csum ],
		[ _('TX Checksum Offload'), 'tx_csum', nicSrc.tx_csum ],
		[ _('Scatter-Gather'), 'sg', nicSrc.sg ],
		[ _('TCP Segmentation Offload (IPv4)'), 'tso', nicSrc.tso ],
		[ _('TCP Segmentation Offload (IPv6)'), 'tso_v6', nicSrc.tso_v6 ],
		[ _('Generic Segmentation Offload'), 'gso', nicSrc.gso ],
		[ _('Generic Receive Offload'), 'gro', nicSrc.gro ]
	];
	var nicEnabledCnt = nicRows.filter(function(r) { return r[2] === true || r[2] === 1 || r[2] === 'on'; }).length;
	var nicHasAny = nicRows.some(function(r) { return r[2] !== undefined && r[2] !== null; });

	var nicCard = q.card(
		_('Live NIC Offload Features (ethtool -k)'),
		q.badge(nicHasAny ? _('%d / %d on · %s').format(nicEnabledCnt, nicRows.length, nicDev) : _('Unavailable'), nicHasAny ? 'good' : 'warn'),
		[
			E('div', { class: 'aq-table-wrap' }, [
				E('table', { class: 'aq-table' }, [
					E('thead', {}, [
						E('tr', {}, [
							E('th', {}, [_('Feature')]),
							E('th', {}, [_('Key')]),
							E('th', {}, [_('State')])
						])
					]),
					E('tbody', {}, nicRows.map(function(r) {
						return E('tr', {}, [
							E('td', {}, [r[0]]),
							E('td', { class: 'aq-mono' }, [r[1]]),
							E('td', {}, [featBadge(r[2])])
						]);
					}))
				])
			])
		]
	);

	var pcs = (data && data.pcs) || {};
	var pcsPorts = pcs.ports || [];
	var fe = (data && data.fe_status) || {};
	var qdma0Free = fe.qdma0_free_dscp;
	var qdma1Free = fe.qdma1_free_dscp;
	var dscpMax = 16384;

	var pcsCard = q.card(
		_('10G / 2.5G PCS Link & FE / QDMA Waterline'),
		q.badge((pcs.available || fe.available) ? _('Telemetry Live') : _('Unavailable'), (pcs.available || fe.available) ? 'good' : 'warn'),
		[
			E('div', { class: 'aq-table-wrap' }, [
				E('table', { class: 'aq-table' }, [
					E('thead', {}, [
						E('tr', {}, [
							E('th', {}, [_('PCS Port')]),
							E('th', {}, [_('Link')]),
							E('th', {}, [_('Speed')]),
							E('th', {}, [_('Rate Adaptation')]),
							E('th', {}, [_('Digital Resets')])
						])
					]),
					E('tbody', {}, pcsPorts.length ? pcsPorts.map(function(p) {
						var up = !!p.link;
						return E('tr', {}, [
							E('td', { class: 'aq-mono' }, [E('strong', {}, [(p.port != null && p.port !== '') ? String(p.port) : '—'])]),
							E('td', {}, [q.badge(up ? _('Up') : _('Down'), up ? 'good' : '')]),
							E('td', { class: 'aq-mono' }, [p.speed_mbps != null ? _('%d Mbps').format(p.speed_mbps) : '—']),
							E('td', {}, [p.rate_adaptation ? q.badge(_('Active'), 'info') : q.badge(_('Off'), '')]),
							E('td', { class: 'aq-mono' }, [p.global_digital_reset_count != null ? fmtNum(p.global_digital_reset_count) : '—'])
						]);
					}) : [
						E('tr', {}, [
							E('td', { colspan: 5, class: 'aq-note' }, [
								pcs.available ? _('No PCS ports reported.') : _('PCS link telemetry is not available on this kernel.')
							])
						])
					])
				])
			]),
			E('div', { class: 'aq-grid', style: 'margin:12px 0 0' }, [
				E('div', { class: 'aq-notice', style: 'margin:0' }, [
					E('div', { style: 'font-weight:600;margin-bottom:4px' }, [_('QDMA0 Free Descriptors')]),
					E('div', { class: 'aq-mono', style: 'font-size:16px;font-weight:600' }, [
						qdma0Free != null ? _('%s / %s').format(fmtNum(qdma0Free), fmtNum(dscpMax)) : '—'
					]),
					qdma0Free != null ? q.meterBar(Math.max(0, dscpMax - Number(qdma0Free)), dscpMax) : null
				]),
				E('div', { class: 'aq-notice', style: 'margin:0' }, [
					E('div', { style: 'font-weight:600;margin-bottom:4px' }, [_('QDMA1 Free Descriptors')]),
					E('div', { class: 'aq-mono', style: 'font-size:16px;font-weight:600' }, [
						qdma1Free != null ? _('%s / %s').format(fmtNum(qdma1Free), fmtNum(dscpMax)) : '—'
					]),
					qdma1Free != null ? q.meterBar(Math.max(0, dscpMax - Number(qdma1Free)), dscpMax) : null
				]),
				E('div', { class: 'aq-notice', style: 'margin:0' }, [
					E('div', { style: 'font-weight:600;margin-bottom:4px' }, [_('GDMA2 RX OK / Drop')]),
					E('div', { class: 'aq-mono', style: 'font-size:14px;font-weight:600' }, [
						fe.available
							? (fmtNum(fe.gdma2_rx_ok || 0) + ' / ' + fmtNum(fe.gdma2_rx_drop || 0))
							: '—'
					]),
					E('div', { class: 'aq-note', style: 'margin:4px 0 0' }, [
						fe.available
							? _('IQ p2 / total: %s / %s').format(fmtNum(fe.p2_iq_pcnt || 0), fmtNum(fe.total_iq_pcnt || 0))
							: _('FE telemetry unavailable')
					])
				])
			])
		]
	);

	var steer = txOffload.steering || (data && data.rx_steering) || {};
	var steerDevs = steer.devs || [];
	var rfsVal = steer.rfs_global != null ? Number(steer.rfs_global) : (steer.rps_sock_flow_entries != null ? Number(steer.rps_sock_flow_entries) : 0);
	var irqText = Array.isArray(steer.irqs)
		? steer.irqs.map(function(it) { return (it.name || it.irq) + ': CPU' + (it.cpu != null ? it.cpu : it.affinity); }).join(' · ')
		: (steer.irq_cpu != null ? ('CPU' + steer.irq_cpu) : '—');

	var steerCard = q.card(
		_('RX IRQ Affinity & RPS / RFS Steering'),
		q.badge(rfsVal > 0 ? _('RFS %s').format(fmtNum(rfsVal)) : _('RFS Off'), rfsVal > 0 ? 'good' : ''),
		[
			E('p', { class: 'aq-note', style: 'margin:0 0 10px' }, [
				_('IRQ Affinity: %s · Global RFS Flow Entries: %s').format(irqText || '—', fmtNum(rfsVal))
			]),
			E('div', { class: 'aq-table-wrap' }, [
				E('table', { class: 'aq-table' }, [
					E('thead', {}, [
						E('tr', {}, [
							E('th', {}, [_('Device')]),
							E('th', {}, [_('RPS CPUs Mask')]),
							E('th', {}, [_('RPS Flow Count')])
						])
					]),
					E('tbody', {}, steerDevs.length ? steerDevs.map(function(d) {
						return E('tr', {}, [
							E('td', { class: 'aq-mono' }, [E('strong', {}, [d.device || '—'])]),
							E('td', { class: 'aq-mono' }, [d.rps_cpus != null ? ('0x' + String(d.rps_cpus).replace(/^0x/i, '')) : '—']),
							E('td', { class: 'aq-mono' }, [d.rps_flow_cnt != null ? fmtNum(d.rps_flow_cnt) : '0'])
						]);
					}) : [
						E('tr', {}, [
							E('td', { colspan: 3, class: 'aq-note' }, [_('No RX steering interfaces reported.')])
						])
					])
				])
			])
		]
	);

	var sdp = (data && data.silicon_dp) || {};
	var lro = sdp.lro || {};
	var lroQdmas = Array.isArray(lro.qdmas) ? lro.qdmas : [];
	var aqm = sdp.aqm || {};
	var aqmQdmas = Array.isArray(aqm.qdmas) ? aqm.qdmas : [];
	var erates = sdp.egress_rates || {};
	var erChans = Array.isArray(erates.channels) ? erates.channels : [];
	var tcpCc = sdp.tcp_cc || {};
	var ccAvail = Array.isArray(tcpCc.available) ? tcpCc.available : [];
	var canWrite = L.hasViewPermission();

	function runSiliconAction(btn, action, qdma, enabled, timeUs, fastReplace, cc) {
		if (btn) btn.disabled = true;
		q.callSetSiliconTuning(action, qdma || 0, enabled ? 1 : 0, timeUs || 20000, fastReplace ? 1 : 0, cc || '').then(function(res) {
			if (res && res.ok) {
				if (onRefresh) onRefresh();
			} else {
				window.alert((res && res.error) ? res.error : _('Operation failed'));
			}
		}).catch(function(err) {
			window.alert((err && err.message) ? err.message : _('RPC failed'));
		}).finally(function() {
			if (btn) btn.disabled = false;
		});
	}

	var lroAnyOn = lroQdmas.some(function(x) { return x.enabled || x.force; });
	var lroCard = q.card(
		_('32 KiB Multi-GDM Hardware LRO & Live Egress Rates'),
		q.badge(lro.available ? (lroAnyOn ? _('HW LRO Active') : _('Standby')) : _('Unavailable'), lroAnyOn ? 'good' : (lro.available ? '' : 'warn')),
		[
			E('div', { class: 'aq-table-wrap' }, [
				E('table', { class: 'aq-table' }, [
					E('thead', {}, [
						E('tr', {}, [
							E('th', {}, [_('QDMA')]),
							E('th', {}, [_('State')]),
							E('th', {}, [_('Agg Size / Num')]),
							E('th', {}, [_('Coalesced / Avg Segs')]),
							E('th', {}, [_('Control')])
						])
					]),
					E('tbody', {}, lroQdmas.length ? lroQdmas.map(function(row) {
						var active = row.enabled || row.force;
						var togBtn = E('button', {
							type: 'button',
							class: 'btn cbi-button aq-btn-sm' + (active ? '' : ' cbi-button-action'),
							disabled: !canWrite,
							click: function() { runSiliconAction(togBtn, 'lro_toggle', row.id, !active, 0, 0, ''); }
						}, [active ? _('Disable Force') : _('Force 32K On')]);
						var aggBtn = E('button', {
							type: 'button',
							class: 'btn cbi-button aq-btn-sm',
							disabled: !canWrite,
							style: 'margin-left:6px',
							click: function() { runSiliconAction(aggBtn, 'lro_agg_32k', row.id, 1, 0, 0, ''); }
						}, [_('32K Preset')]);
						return E('tr', {}, [
							E('td', { class: 'aq-mono' }, [E('strong', {}, [row.id === 0 ? _('QDMA0 (LAN)') : _('QDMA1 (WAN)')])]),
							E('td', {}, [
								q.badge(active ? _('On') : _('Off'), active ? 'good' : ''),
								' ',
								E('span', { class: 'aq-mono aq-note' }, [row.en_hex || '0x00'])
							]),
							E('td', { class: 'aq-mono' }, [_('%s B / %d segs').format(fmtNum(row.agg_size), row.agg_num || 0)]),
							E('td', { class: 'aq-mono' }, [_('%s pkts · %s avg').format(fmtNum(row.pkts), row.avg_segs || '0.00')]),
							E('td', {}, [togBtn, aggBtn])
						]);
					}) : [
						E('tr', {}, [E('td', { colspan: 5, class: 'aq-note' }, [_('Hardware LRO debugfs (/sys/kernel/debug/ppe/lro) unavailable.')])])
					])
				])
			]),
			lroQdmas.length ? E('div', { class: 'aq-actions-row', style: 'margin-top:8px' }, [
				E('button', {
					type: 'button',
					class: 'btn cbi-button aq-btn-sm',
					disabled: !canWrite,
					click: function(ev) { runSiliconAction(ev.currentTarget, 'lro_reset', 0, 0, 0, 0, ''); }
				}, [_('Reset LRO Counters')]),
				E('span', { class: 'aq-note', style: 'margin-left:8px' }, [
					erChans.length
						? _('Active HW Egress Meters: %s').format(erChans.slice(0, 8).map(function(c) {
							return (c.role === 'wan' ? 'WAN' : 'LAN') + ' ch' + c.ch + '=' + c.raw_rate;
						}).join(' · '))
						: _('Hardware egress rate meters idle')
				])
			]) : null
		]
	);

	var aqmAnyOn = aqmQdmas.some(function(x) { return x.aging_en; });
	var aqmCard = q.card(
		_('QDMA Hardware Packet-Aging AQM & TCP Congestion (BBR)'),
		q.badge(aqm.available ? (aqmAnyOn ? _('Aging AQM On') : _('WRED Only')) : _('Unavailable'), aqmAnyOn ? 'good' : (aqm.available ? 'info' : 'warn')),
		[
			E('div', { class: 'aq-table-wrap' }, [
				E('table', { class: 'aq-table' }, [
					E('thead', {}, [
						E('tr', {}, [
							E('th', {}, [_('Direction')]),
							E('th', {}, [_('WRED')]),
							E('th', {}, [_('Aging AQM')]),
							E('th', {}, [_('Threshold / Drops')]),
							E('th', {}, [_('Quick Policy')])
						])
					]),
					E('tbody', {}, aqmQdmas.length ? aqmQdmas.map(function(row) {
						var ms = Math.round((row.time_us || 0) / 1000);
						var makePresetBtn = function(label, en, tus) {
							var active = (en && row.aging_en && Math.abs((row.time_us || 0) - tus) < 1000) || (!en && !row.aging_en);
							return E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm' + (active ? ' cbi-button-action' : ''),
								disabled: !canWrite,
								style: 'margin-right:4px',
								click: function(ev) { runSiliconAction(ev.currentTarget, 'aqm_set', row.id, en, tus, 1, ''); }
							}, [label]);
						};
						return E('tr', {}, [
							E('td', { class: 'aq-mono' }, [E('strong', {}, [row.id === 0 ? _('QDMA0 (LAN)') : _('QDMA1 (WAN)')])]),
							E('td', {}, [row.wred_en != null ? featBadge(row.wred_en) : q.badge('—', '')]),
							E('td', {}, [
								featBadge(row.aging_en),
								row.fast_replace ? E('span', { class: 'aq-note', style: 'margin-left:4px' }, ['fast-repl']) : null
							]),
							E('td', { class: 'aq-mono' }, [_('%d ms · %s drops').format(ms, fmtNum(row.drops))]),
							E('td', {}, [
								makePresetBtn(_('Off'), false, 20000),
								makePresetBtn('10 ms', true, 10000),
								makePresetBtn('20 ms', true, 20000),
								makePresetBtn('50 ms', true, 50000)
							])
						]);
					}) : [
						E('tr', {}, [E('td', { colspan: 5, class: 'aq-note' }, [_('QDMA hardware AQM node unavailable.')])])
					])
				])
			]),
			E('div', { class: 'aq-actions-row', style: 'margin-top:12px;align-items:center' }, [
				E('strong', { style: 'margin-right:8px' }, [_('TCP Congestion Control:')]),
				ccAvail.length ? E('span', {}, ccAvail.map(function(cc) {
					var isCur = cc === tcpCc.current;
					return E('button', {
						type: 'button',
						class: 'btn cbi-button aq-btn-sm' + (isCur ? ' cbi-button-action' : ''),
						disabled: !canWrite || isCur,
						style: 'margin-right:6px',
						click: function(ev) { runSiliconAction(ev.currentTarget, 'tcp_cc', 0, 0, 0, 0, cc); }
					}, [cc.toUpperCase() + (isCur ? ' ✓' : '')]);
				})) : E('span', { class: 'aq-note' }, [tcpCc.current || '—']),
				tcpCc.default_qdisc ? E('span', { class: 'aq-note', style: 'margin-left:8px' }, [_('Default qdisc: %s').format(tcpCc.default_qdisc)]) : null
			])
		]
	);

	dom.content(container, [
		q.guideCard(_('AN7581 Hardware Offload Telemetry Overview'), [
			_('1. Displays live read-only telemetry from Airoha AN7581 PPE1/PPE2 flow tables (%s SRAM / %s DRAM entries), fw4 flowtable flags, and SRCMAC offload entries.').format(fmtNum(sramMax), fmtNum(dramMax)),
			_('2. NIC offload flags reflect live ethtool -k state directly from the Ethernet driver rather than synthetic configuration switches.'),
			_('3. Hardware LRO, QDMA packet-aging AQM, WRED, and TCP BBR controls talk directly to the AN7581 kernel dataplane without CPU qdisc overhead.')
		]),
		E('div', { class: 'aq-grid' }, [
			ppeCard,
			nicCard
		]),
		lroCard,
		aqmCard,
		pcsCard,
		steerCard
	]);
}

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	render: function() {
		var liveMount = E('div');
		var npuMount = E('div');
		var refreshNpu = npuHook.mount(npuMount, [ 'sqm', 'sqm_dl', 'dpi', 'tunnel', 'tunnel_decap' ], _('OpenNPU Coprocessor Offload Summary'), true);
		var combinedLive = E('div', {}, [ liveMount, npuMount ]);

		function triggerRefresh() {
			q.callStatusScoped('offload').then(function(next) {
				if (next) renderLiveOffload(liveMount, next, triggerRefresh);
			});
		}

		return q.setupLivePage(
			_('Hardware Acceleration & Silicon Offload'),
			_('Live Airoha AN7581 PPE1/PPE2 flow table, ethtool NIC offload features, 32 KiB HW LRO, QDMA aging AQM, BBR, 10G/2.5G PCS link, and RX IRQ steering.'),
			combinedLive,
			function(next) {
				renderLiveOffload(liveMount, next, triggerRefresh);
				refreshNpu();
			},
			null,
			{ hideApply: true, statusScope: 'offload' }
		);
	}
});
