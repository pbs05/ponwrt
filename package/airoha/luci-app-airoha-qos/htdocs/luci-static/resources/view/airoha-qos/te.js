// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require view';
'require dom';
'require airoha-qos.common as q';

function fmtNum(n) {
	if (n == null || !isFinite(Number(n)))
		return '—';
	return Number(n).toLocaleString();
}

function fmtCompact(n) {
	var v = Number(n || 0);
	if (!isFinite(v) || v <= 0)
		return '0';
	if (v >= 1e9)
		return (v / 1e9).toFixed(1) + 'G';
	if (v >= 1e6)
		return (v / 1e6).toFixed(1) + 'M';
	if (v >= 1e4)
		return (v / 1e3).toFixed(1) + 'K';
	return v.toLocaleString();
}

var Q_COLORS = [
	'var(--aq-q0, #be123c)', 'var(--aq-q1, #b45309)', 'var(--aq-q2, #64748b)', 'var(--aq-q3, #475569)',
	'var(--aq-q4, #2e63ff)', 'var(--aq-q5, #0284c7)', 'var(--aq-q6, #059669)', 'var(--aq-q7, #4338ca)'
];

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	render: function() {
		var liveMount = E('div');
		var showAllChannels = false;
		var showAllSlots = false;
		var lastData = null;

		function renderLive(data) {
			if (data)
				lastData = data;
			var d = lastData || {};
			var ppe = d.ppe || {};
			var fe = d.fe_status || {};
			var qdma = d.qdma_queues || {};
			var stats = d.airoha_qos_stats || {};
			var preset = d.queue_preset || 'smart_default';

			var sramMax = Number(ppe.sram_entries != null ? ppe.sram_entries : (ppe.sram_max != null ? ppe.sram_max : (ppe.ppe2_present ? 16384 : 8192)));
			var dramMax = Number(ppe.dram_entries != null ? ppe.dram_entries : (ppe.dram_max != null ? ppe.dram_max : 16384));
			var ppeTotal = ppe.entries != null ? Number(ppe.entries) : 0;

			var dscpMax = 16384;
			var q0Free = fe.qdma0_free_dscp;
			var q1Free = fe.qdma1_free_dscp;
			var minFree = (q0Free != null && q1Free != null)
				? Math.min(Number(q0Free), Number(q1Free))
				: (q0Free != null ? Number(q0Free) : (q1Free != null ? Number(q1Free) : null));

			var slots = stats.slots || [];
			var vipCap = Number(stats.vip_slots || 8);
			var feVipSlots = Number(stats.fe_vip_slots || 10);
			var userCap = Number(stats.user_slots || 56);
			var usedVip = 0;
			var usedUser = 0;
			slots.forEach(function(s) {
				if (!s.used)
					return;
				var isVip = String(s.role || '').toLowerCase().indexOf('vip') >= 0 || Number(s.slot) < vipCap;
				if (isVip)
					usedVip++;
				else
					usedUser++;
			});
			var totalIfcUsed = usedVip + usedUser;
			var totalIfcCap = Math.max(1, vipCap + userCap);

			var shaperList = stats.shapers || [];
			var shaperCount = stats.shaper_count != null ? Number(stats.shaper_count) : shaperList.length;
			var dpiRulesUsed = Number(stats.dpi_rules_used || 0);
			var omciNum = stats.omci_gem != null ? Number(stats.omci_gem) : 0xffff;
			var omciActive = isFinite(omciNum) && omciNum >= 0 && omciNum < 0xffff;

			/* KPI Row */
			var kpiPpe = q.card(
				_('PPE2 Active Entries'),
				q.badge(ppe.available ? _('Active') : _('Standby'), ppe.available ? 'good' : ''),
				[
					E('div', { class: 'aq-kpi' }, [fmtNum(ppeTotal)]),
					q.meterBar(ppeTotal, Math.max(1, sramMax + dramMax), true),
					E('p', { class: 'aq-note' }, [
						_('Capacity: %s SRAM + %s DRAM (%s total)').format(
							fmtNum(sramMax), fmtNum(dramMax), fmtNum(sramMax + dramMax)
						)
					])
				]
			);

			var kpiDscp = q.card(
				_('QDMA Free Descriptors'),
				q.badge(fe.available ? (minFree != null && minFree < 1024 ? _('Low Pool') : _('Healthy')) : _('Unavailable'),
					fe.available ? (minFree != null && minFree < 1024 ? 'warn' : 'good') : ''),
				[
					E('div', { class: 'aq-kpi' }, [
						(q0Free != null || q1Free != null)
							? ((q0Free != null ? fmtNum(q0Free) : '—') + ' / ' + (q1Free != null ? fmtNum(q1Free) : '—'))
							: '—'
					]),
					minFree != null ? q.meterBar(Math.max(0, dscpMax - minFree), dscpMax) : null,
					E('p', { class: 'aq-note' }, [
						_('QDMA0 / QDMA1 free out of %s descriptors each.').format(fmtNum(dscpMax))
					])
				]
			);

			var kpiIfc = q.card(
				_('IFC Active Slots'),
				q.badge(stats.available ? _('%d / %d').format(totalIfcUsed, totalIfcCap) : _('Unavailable'), stats.available ? 'info' : ''),
				[
					E('div', { class: 'aq-kpi' }, [
						stats.available ? _('%d slots').format(totalIfcUsed) : '—'
					]),
					q.meterBar(totalIfcUsed, totalIfcCap, true),
					E('p', { class: 'aq-note' }, [
						_('VIP %d / %d · User %d / %d · FE VIP %d').format(
							usedVip, vipCap, usedUser, userCap, feVipSlots
						)
					])
				]
			);

			var kpiShapers = q.card(
				_('QDMA Shapers & DPI Rules'),
				q.badge(omciActive ? ('OMCI GEM 0x' + omciNum.toString(16)) : _('Standard'), omciActive ? 'good' : ''),
				[
					E('div', { class: 'aq-kpi' }, [
						_('%d shapers · %d rules').format(shaperCount, dpiRulesUsed)
					]),
					E('p', { class: 'aq-note' }, [
						_('Active queue preset: %s').format(preset)
					])
				]
			);

			/* Card 1: QDMA 8-Queue Hardware Matrix (1 row per channel, 8 queues across) */
			var qList = qdma.queues || [];
			var chanMap = {};
			var chanOrder = [];
			var activeQueueCount = 0;
			qList.forEach(function(item) {
				var ch = item.channel != null ? Number(item.channel) : 0;
				var qn = item.queue != null ? Number(item.queue) : 0;
				if (!chanMap[ch]) {
					chanMap[ch] = { ch: ch, queues: {}, activeCnt: 0, totalPkts: 0 };
					chanOrder.push(ch);
				}
				var pkts = Number(item.packets || 0);
				var act = !!item.active;
				chanMap[ch].queues[qn] = { active: act, packets: pkts, bytes: Number(item.bytes || 0) };
				if (act) {
					chanMap[ch].activeCnt++;
					activeQueueCount++;
				}
				chanMap[ch].totalPkts += pkts;
			});
			chanOrder.sort(function(a, b) { return a - b; });

			var visibleChans = showAllChannels
				? chanOrder
				: chanOrder.filter(function(ch) {
					var c = chanMap[ch];
					return ch === 0 || c.activeCnt > 0 || c.totalPkts > 0;
				});

			var toggleChansBtn = chanOrder.length > visibleChans.length || showAllChannels ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				click: function() {
					showAllChannels = !showAllChannels;
					renderLive(null);
				}
			}, [showAllChannels ? _('Active Channels Only') : _('Show All %d Channels').format(chanOrder.length)]) : null;

			var qRows = visibleChans.map(function(ch) {
				var c = chanMap[ch];
				var cells = [
					E('td', { class: 'aq-mono', style: 'white-space:nowrap' }, [
						E('strong', {}, ['CH' + ch])
					])
				];
				for (var qn = 0; qn < 8; qn++) {
					var info = c.queues[qn] || { active: false, packets: 0, bytes: 0 };
					var cls = 'aq-qdma-cell' + (info.packets > 0 ? ' is-traffic' : (info.active ? ' is-active' : ' is-idle'));
					var tip = 'CH' + ch + ' Q' + qn + ' · ' + (info.active ? _('Active') : _('Idle')) + ' · ' + fmtNum(info.packets) + ' pkts';
					cells.push(E('td', { style: 'padding:6px 5px' }, [
						E('span', { class: cls, title: tip }, [
							E('span', { class: 'aq-qdma-dot', style: 'background:' + (info.active ? Q_COLORS[qn] : 'var(--aq-muted)') }),
							E('span', {}, [fmtCompact(info.packets)])
						])
					]));
				}
				cells.push(E('td', { class: 'aq-mono', style: 'white-space:nowrap;text-align:right' }, [
					E('span', { class: c.activeCnt > 0 ? '' : 'aq-note' }, [c.activeCnt + '/8']),
					' · ',
					fmtCompact(c.totalPkts)
				]));
				return E('tr', {}, cells);
			});
			if (!qRows.length) {
				qRows.push(E('tr', {}, [
					E('td', { colspan: 10, class: 'aq-note' }, [
						qdma.available ? _('No QDMA queue counters reported.') : _('QDMA queue telemetry is not exposed by the current kernel.')
					])
				]));
			}

			var shaperRows = shaperList.map(function(s) {
				return E('tr', {}, [
					E('td', { class: 'aq-mono' }, [s.ch != null ? ('CH' + s.ch) : '—']),
					E('td', { class: 'aq-mono' }, [q.formatBps(s.bps || 0)])
				]);
			});

			var qdmaHeaderRight = E('div', { style: 'display:flex;align-items:center;gap:8px;flex-wrap:wrap' }, [
				q.badge(_('%d / %d active').format(activeQueueCount, qList.length || 256), activeQueueCount > 0 ? 'good' : ''),
				q.badge(_('Preset: %s').format(preset), 'info'),
				toggleChansBtn
			]);

			var qHeadCells = [E('th', {}, [_('Channel')])];
			for (var hq = 0; hq < 8; hq++) {
				qHeadCells.push(E('th', { style: 'text-align:center;padding:8px 5px' }, [q.queueTag(hq)]));
			}
			qHeadCells.push(E('th', { style: 'text-align:right' }, [_('Active / Pkts')]));

			var cardQdma = q.card(
				_('QDMA 8-Queue Hardware Status'),
				qdmaHeaderRight,
				[
					E('div', { class: 'aq-table-wrap' }, [
						E('table', { class: 'aq-table aq-qdma-matrix' }, [
							E('thead', {}, [E('tr', {}, qHeadCells)]),
							E('tbody', {}, qRows)
						])
					]),
					E('p', { class: 'aq-note', style: 'margin:8px 0 0' }, [
						_('Showing %d of %d channels. Hardware forwarded packet counters cover CH0–CH2 (24 QDMA DBG_CNTR slots); CH3–CH31 report active/idle queue state.').format(visibleChans.length, chanOrder.length || 32)
					]),
					E('div', { style: 'margin-top:14px' }, [
						E('div', { class: 'aq-note', style: 'font-weight:600;color:var(--aq-text);margin:0 0 8px' }, [
							_('Configured Hardware Shapers (%d)').format(shaperCount)
						]),
						shaperRows.length
							? E('div', { class: 'aq-table-wrap' }, [
								E('table', { class: 'aq-table' }, [
									E('thead', {}, [
										E('tr', {}, [
											E('th', {}, [_('Channel')]),
											E('th', {}, [_('Rate Cap')])
										])
									]),
									E('tbody', {}, shaperRows)
								])
							])
							: E('p', { class: 'aq-note', style: 'margin:0' }, [_('No per-channel hardware shapers configured.')])
					]),
					E('div', { class: 'aq-actions-row' }, [
						E('a', { href: L.url('admin/network/airoha_qos/ports'), class: 'btn cbi-button aq-btn-sm' }, [_('Port Shaping & 8-VoQ')]),
						E('a', { href: L.url('admin/network/airoha_qos/cockpit'), class: 'btn cbi-button aq-btn-sm' }, [_('Live Cockpit')])
					])
				]
			);

			/* Card 2: FE / QDMA Descriptor Pool & Buffer Health */
			var rxDrop = Number(fe.gdma2_rx_drop || 0);
			var cardFe = q.card(
				_('FE / QDMA Descriptor Pool & Buffer Health'),
				q.badge(fe.available ? (rxDrop > 0 ? _('Drops Observed') : _('Nominal')) : _('Unavailable'),
					fe.available ? (rxDrop > 0 ? 'warn' : 'good') : ''),
				[
					E('div', { class: 'aq-table-wrap' }, [
						E('table', { class: 'aq-table' }, [
							E('thead', {}, [
								E('tr', {}, [
									E('th', {}, [_('Metric')]),
									E('th', {}, [_('Value')]),
									E('th', {}, [_('Notes')])
								])
							]),
							E('tbody', {}, [
								E('tr', {}, [
									E('td', {}, [_('QDMA0 Free Descriptors')]),
									E('td', { class: 'aq-mono' }, [q0Free != null ? fmtNum(q0Free) : '—']),
									E('td', { class: 'aq-note' }, [_('Out of %s TX/RX descriptors').format(fmtNum(dscpMax))])
								]),
								E('tr', {}, [
									E('td', {}, [_('QDMA1 Free Descriptors')]),
									E('td', { class: 'aq-mono' }, [q1Free != null ? fmtNum(q1Free) : '—']),
									E('td', { class: 'aq-note' }, [_('Out of %s TX/RX descriptors').format(fmtNum(dscpMax))])
								]),
								E('tr', {}, [
									E('td', {}, [_('Port 2 Input Queue Count')]),
									E('td', { class: 'aq-mono' }, [fe.p2_iq_pcnt != null ? fmtNum(fe.p2_iq_pcnt) : '—']),
									E('td', { class: 'aq-note' }, ['p2_iq_pcnt'])
								]),
								E('tr', {}, [
									E('td', {}, [_('Total FE Input Queue Count')]),
									E('td', { class: 'aq-mono' }, [fe.total_iq_pcnt != null ? fmtNum(fe.total_iq_pcnt) : '—']),
									E('td', { class: 'aq-note' }, ['total_iq_pcnt'])
								]),
								E('tr', {}, [
									E('td', {}, [_('GDMA2 RX OK')]),
									E('td', { class: 'aq-mono' }, [fe.gdma2_rx_ok != null ? fmtNum(fe.gdma2_rx_ok) : '—']),
									E('td', { class: 'aq-note' }, ['gdma2_rx_ok'])
								]),
								E('tr', {}, [
									E('td', {}, [_('GDMA2 RX Drop')]),
									E('td', { class: 'aq-mono', style: rxDrop > 0 ? 'color:var(--aq-warn);font-weight:600' : '' }, [fe.gdma2_rx_drop != null ? fmtNum(rxDrop) : '—']),
									E('td', { class: 'aq-note' }, ['gdma2_rx_drop'])
								])
							])
						])
					])
				]
			);

			/* Card 3: IFC 64-Slot Control-Plane VIP Cage & User Rules */
			var visibleSlots = showAllSlots
				? slots
				: slots.filter(function(s) {
					var id = Number(s.slot);
					var role = String(s.role || '').toLowerCase();
					return id < 8 || role.indexOf('vip') >= 0 || !!s.used || Number(s.packets || 0) > 0 || Number(s.bytes || 0) > 0;
				});

			var toggleSlotsBtn = slots.length ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				click: function() {
					showAllSlots = !showAllSlots;
					renderLive(null);
				}
			}, [showAllSlots ? _('Show VIP & Active Only') : _('Show All 64 Slots')]) : null;

			var slotRows = visibleSlots.map(function(s) {
				var roleStr = String(s.role || 'user');
				var isVip = roleStr.toLowerCase().indexOf('vip') >= 0;
				var used = !!s.used;
				return E('tr', {}, [
					E('td', { class: 'aq-mono' }, [String(s.slot)]),
					E('td', {}, [q.badge(isVip ? roleStr.toUpperCase() : _('User'), isVip ? 'info' : '')]),
					E('td', {}, [q.badge(used ? _('Active') : _('Free'), used ? 'good' : '')]),
					E('td', { class: 'aq-mono' }, [fmtNum(s.packets || 0)]),
					E('td', { class: 'aq-mono' }, [q.formatBytes(s.bytes || 0)])
				]);
			});
			if (!slotRows.length) {
				slotRows.push(E('tr', {}, [
					E('td', { colspan: 5, class: 'aq-note' }, [
						stats.available ? _('No active IFC slots match the current filter.') : _('IFC 64-slot telemetry is not exposed by the current kernel.')
					])
				]));
			}

			var cardIfc = q.card(
				_('IFC 64-Slot Control-Plane VIP Cage & User Rules'),
				toggleSlotsBtn || q.badge(stats.available ? _('%d visible').format(visibleSlots.length) : _('Unavailable'), ''),
				[
					E('div', { class: 'aq-table-wrap' }, [
						E('table', { class: 'aq-table' }, [
							E('thead', {}, [
								E('tr', {}, [
									E('th', {}, [_('Slot')]),
									E('th', {}, [_('Role')]),
									E('th', {}, [_('State')]),
									E('th', {}, [_('Packets')]),
									E('th', {}, [_('Bytes')])
								])
							]),
							E('tbody', {}, slotRows)
						])
					])
				]
			);

			var navCard = q.card(_('Related Hardware & Security Views'), null, [
				E('div', { style: 'display:flex;flex-wrap:wrap;gap:8px' }, [
					E('a', { href: L.url('admin/network/airoha_qos/ports'), class: 'btn cbi-button aq-btn-sm' }, [_('Port 8-VoQ Shaping & Autorate')]),
					E('a', { href: L.url('admin/network/airoha_qos/dos'), class: 'btn cbi-button aq-btn-sm' }, [_('DoS & Flood Protection (Netfilter)')]),
					E('a', { href: L.url('admin/network/airoha_qos/mirror'), class: 'btn cbi-button aq-btn-sm' }, [_('Port Traffic Mirroring')]),
					E('a', { href: L.url('admin/network/airoha_accel/offload'), class: 'btn cbi-button aq-btn-sm' }, [_('Forwarding Offload')])
				])
			]);

			dom.content(liveMount, [
				q.guideCard(_('AN7581 Hardware Pipeline & QDMA / IFC Telemetry'), [
					_('1. Monitors the Airoha AN7581 forwarding pipeline directly: PPE2 SRAM/DRAM flow capacity, QDMA 8-queue packet counters, and active per-channel hardware shapers.'),
					_('2. Descriptor pool health reports live free descriptors on QDMA0 and QDMA1 (out of 16,384) along with FE input queue counts and GDMA2 RX drops.'),
					_('3. IFC slots 0–7 reserve the control-plane VIP cage; user slots hold host/DPI classification entries with per-slot packet and byte counters.')
				]),
				E('div', { class: 'aq-grid' }, [kpiPpe, kpiDscp, kpiIfc, kpiShapers]),
				cardQdma,
				cardFe,
				cardIfc,
				navCard
			]);
		}

		return q.setupLivePage(
			_('Hardware Pipeline & QDMA / IFC Telemetry'),
			_('Live telemetry for Airoha AN7581 PPE2 entries, QDMA 8-queue hardware counters, descriptor pools, and the 64-slot IFC VIP cage.'),
			liveMount,
			function(next) { renderLive(next); },
			null,
			{ hideApply: true, statusScope: 'te' }
		);
	}
});
