// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require dom';
'require ui';
'require view';
'require airoha-qos.common as qos';
'require airoha-qos.npu_hook as npuHook';

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	render: function() {
		var liveMount = E('div');
		var npuBadgeMount = E('span', { style: 'display:inline-flex;align-items:center' });
		var refreshNpuBadge = npuHook.mountBadge(npuBadgeMount, ['sqm', 'sqm_dl'], _('OpenNPU SQM'));
		var strictSel = null;

		function applyQueuePreset(presetId, refreshFn) {
			var sb = strictSel ? parseInt(strictSel.value, 10) : -1;
			qos.callApplyQueuePreset(presetId, sb, []).then(function(res) {
				if (res && res.ok)
					ui.addNotification(null, E('p', {}, [_('Hardware 8-VoQ weight preset "%s" applied with zero reboot.').format(presetId)]), 'info');
				else
					ui.addNotification(null, E('p', {}, [_('Failed to apply queue preset: %s').format(res ? res.error : '')]), 'warning');
				if (refreshFn) refreshFn();
			}).catch(function(err) {
				ui.addNotification(null, E('p', {}, [err.message || String(err)]), 'error');
			});
		}

		function applyScenario(presetId, label, refreshFn) {
			qos.callApplyPreset(presetId).then(function(res) {
				if (res && res.ok)
					ui.addNotification(null, E('p', {}, [_('Scenario "%s" applied to DPI, nftables, and 8-VoQ QDMA/ETS scheduler.').format(label)]), 'info');
				else
					ui.addNotification(null, E('p', {}, [_('Failed to apply scenario: %s').format(res ? res.error : '')]), 'warning');
				if (refreshFn) refreshFn();
			}).catch(function(err) {
				ui.addNotification(null, E('p', {}, [err.message || String(err)]), 'error');
			});
		}

		var lastRefresh = null;
		var canWrite = L.hasViewPermission();

		function renderLive(data) {
			var dpi = data.dpi || {};
			var fe = data.fe_summary || { total: 0, cos_counts: [0,0,0,0,0,0,0,0], cos_high: 0, cos_normal: 0, cos_low: 0, cos_explicit: 0 };
			var feStatus = data.fe_status || {};
			var qStats = data.airoha_qos_stats || {};
			var qdmaQ = data.qdma_queues || {};
			var ar = data.autorate || {};
			var nft = data.nft || {};
			var roles = data.queue_roles || [];
			var curPreset = data.queue_preset || 'smart_default';

			/* 1. Top 4 KPI Cards */
			var dpiAvail = !!dpi.available;
			var dpiTone = !dpiAvail ? 'info' : (dpi.enabled ? 'good' : 'warn');
			var dpiText = !dpiAvail ? _('Hardware Only (No DPI)') : (dpi.enabled ? (nft.dpi_gate ? _('Active · Delay Gate') : _('Active · Passive')) : _('Paused'));
			var dpiCard = qos.card(_('First-Packet L7 DPI'), qos.badge(dpiText, dpiTone), dpiAvail ? [
				E('div', { class: 'aq-kpi' }, [_('%d classified').format(dpi.flows_classified || 0)]),
				E('p', { class: 'aq-note' }, [
					_('SNI %d · QUIC %d · HTTP %d · OAF %d · Anti-BT %d').format(
						dpi.sni_hits || 0, dpi.quic_hits || 0, dpi.http_hits || 0, dpi.oaf_hits || 0, dpi.bt_hits || 0)
				]),
				E('p', { class: 'aq-note' }, [
					_('Elephant %d · PPS Guard %d · Manual %d · Rules %d/%d').format(
						dpi.elephant_hits || 0, dpi.pps_guard_hits || 0, dpi.manual_overrides || 0,
						dpi.dom_rules || 0, dpi.sig_rules || 0)
				])
			] : [
				E('div', { class: 'aq-kpi' }, [_('Hardware Only (No DPI)')]),
				E('p', { class: 'aq-note' }, [
					_('Hardware QoS mode active: PPE2/QDMA 8-VoQ queues, dnsmasq nftset, Port Shaper, and Netfilter DoS run at wire speed with zero DPI overhead.')
				])
			]);

			var ppe = data.ppe || {};
			var hp = data.hostpol || {};
			var ppeEntries = ppe.entries || 0;
			var ppeCap = (ppe.sram_entries || 0) + (ppe.dram_entries || 0);
			var feCard = qos.card(_('PPE2 Hardware Offload'), qos.badge(ppeEntries > 0 ? _('0% Steady CPU') : _('Idle'), ppeEntries > 0 ? 'good' : ''), [
				E('div', { class: 'aq-kpi' }, [_('%d PPE flows').format(ppeEntries)]),
				qos.meterBar(ppeEntries, Math.max(1, ppeCap || 32768), true),
				E('p', { class: 'aq-note' }, [
					_('SRAM %s / DRAM %s · DPI %d/%d · Host limits %d/%d').format(
						Number(ppe.sram_entries || 0).toLocaleString(),
						Number(ppe.dram_entries || 0).toLocaleString(),
						dpi.flows_classified || 0,
						dpi.flows_tracked || 0,
						hp.entries_used || 0,
						hp.entries_max || 128)
				])
			]);

			var q0Free = feStatus.qdma0_free_dscp;
			var q1Free = feStatus.qdma1_free_dscp;
			var rxDrop = Number(feStatus.gdma2_rx_drop || 0);
			var pipeBadge = feStatus.available
				? (rxDrop > 0 ? qos.badge(_('Drops Observed'), 'warn') : qos.badge(_('Pipeline Healthy'), 'good'))
				: qos.badge(qdmaQ.available ? _('QDMA Active') : _('Standby'), qdmaQ.available ? 'good' : '');
			var pipeCard = qos.card(_('FE / QDMA Pipeline Health'), pipeBadge, [
				E('div', { class: 'aq-kpi' }, [
					(q0Free != null || q1Free != null)
						? _('%s / %s free').format(
							q0Free != null ? Number(q0Free).toLocaleString() : '—',
							q1Free != null ? Number(q1Free).toLocaleString() : '—')
						: _('%d shapers').format(qStats.shaper_count || 0)
				]),
				E('p', { class: 'aq-note' }, [
					_('GDMA2 RX drops %d · IQ p2/total %d/%d').format(
						rxDrop, feStatus.p2_iq_pcnt || 0, feStatus.total_iq_pcnt || 0)
				]),
				E('p', { class: 'aq-note' }, [
					_('Host limits: %d/%d · DPI rules: %d · IFC VIP/User: %d/%d').format(
						qStats.hosts_used || (data.hostpol || {}).entries_used || 0,
						qStats.host_slots || (data.hostpol || {}).entries_max || 128,
						qStats.dpi_rules_used || 0,
						(qStats.vip_slots || 0) + (qStats.fe_vip_slots || 0),
						qStats.user_slots || 0)
				])
			]);

			var arTone = ar.running ? (ar.state === 'throttling' ? 'warn' : 'good') : '';
			var arBadge = ar.running ? _('%s · %s').format(ar.state || 'active', ar.backend || 'auto') : _('Standby');
			var arCard = qos.card(_('RTT Autorate Shaper'), qos.badge(arBadge, arTone), [
				E('div', { class: 'aq-kpi' }, [
					ar.running ? qos.formatKbpsLimit(ar.rate_kbps) : _('Not Enabled')
				]),
				E('p', { class: 'aq-note' }, [
					ar.running
						? _('RTT %sms · Baseline %sms · Δ +%sms (%s)').format(
							ar.rtt_ms != null ? ar.rtt_ms : '—',
							ar.baseline_ms != null ? ar.baseline_ms : '—',
							ar.delta_ms != null ? ar.delta_ms : '0',
							ar.reflector || '—')
						: _('Enable RTT Autorate in Port Shaping & Autorate to dynamically adapt uplink rate against ISP bufferbloat.')
				])
			]);

			/* 2. 8-Queue Hardware Telemetry & Hot Weight Presets */
			var totalFlows = Math.max(1, fe.total || 0);
			var cosPktsArr = Array.isArray(nft.cos_packets) ? nft.cos_packets : null;
			var totalNftPkts = 0;
			if (cosPktsArr) {
				for (var ti = 0; ti < 8; ti++)
					totalNftPkts += Number(cosPktsArr[ti] || 0);
			}
			var qRows = [];
			for (var c = 7; c >= 0; c--) {
				var role = roles.filter(function(r) { return r.cos === c; })[0] || { tag: 'Q' + c, name: 'Queue ' + c };
				var cnt = (fe.cos_counts && fe.cos_counts[c]) || 0;
				var dpiHits = ((nft.rules || {})['__dpi_q' + c] || {}).packets || 0;
				var manHits = ((nft.rules || {})['__manual_q' + c] || {}).packets || 0;
				var nftHits = cosPktsArr ? Number(cosPktsArr[c] || 0) : (dpiHits + manHits);
				var pct = fe.total > 0
					? Math.round((cnt / totalFlows) * 100)
					: (totalNftPkts > 0 ? Math.round((nftHits / totalNftPkts) * 100) : 0);
				var pktStr = nftHits >= 10000
					? ((nftHits / 1000).toFixed(1) + 'kp')
					: (nftHits + 'p');
				qRows.push(E('div', { class: 'aq-q-row' }, [
					qos.queueTag(c),
					E('span', { class: 'aq-q-name', style: 'font-weight:500;overflow:hidden;text-overflow:ellipsis;white-space:nowrap' }, [_(role.name)]),
					E('div', { class: 'aq-q-bar', title: cnt + ' flows (' + pct + '%)' + (nftHits > 0 ? (' · ' + nftHits + ' pkts') : '') }, [
						E('span', { class: 'q' + c, style: 'width:' + pct + '%' })
					]),
					E('span', { class: 'aq-mono', style: 'text-align:right;color:var(--aq-muted)' }, [
						'%d (%d%%)%s'.format(cnt, pct, nftHits > 0 ? (' · ' + pktStr) : '')
					])
				]));
			}

			strictSel = E('select', { class: 'aq-sel', disabled: !canWrite ? 'disabled' : null, title: _('Strict Priority Top Bands') }, [
				E('option', { value: '-1', selected: 'selected' }, _('Preset Default SP')),
				E('option', { value: '0' }, _('0 SP (All WRR)')),
				E('option', { value: '1' }, _('1 SP (Q7)')),
				E('option', { value: '2' }, _('2 SP (Q7-Q6)')),
				E('option', { value: '3' }, _('3 SP (Q7-Q5)')),
				E('option', { value: '8' }, _('8 SP (All Strict)'))
			]);

			var qPresets = [
				{ id: 'smart_default', label: _('Smart Default') },
				{ id: 'esports', label: _('Esports Ultra-Low') },
				{ id: 'media_priority', label: _('Media Priority') },
				{ id: 'fair_all', label: _('Fair All-Queue') }
			];

			var qCard = qos.card(_('8-VoQ Hardware Queue Telemetry & Hot Weight Tuning'), qos.badge(_('Preset: %s').format(curPreset), 'info'), [
				E('div', { class: 'aq-q-list' }, qRows),
				E('div', { class: 'aq-toolbar', style: 'margin:4px 0 0;padding-top:10px;border-top:1px solid var(--aq-border)' }, [
					E('span', { class: 'aq-note', style: 'margin:0 4px 0 0;font-weight:600' }, [_('Hot-Apply 8-VoQ Weights:')]),
					strictSel
				].concat(qPresets.map(function(p) {
					return E('button', {
						type: 'button',
						class: 'btn cbi-button aq-btn-sm aq-preset-chip' + (curPreset === p.id ? ' is-active' : ''),
						disabled: !canWrite ? 'disabled' : null,
						click: function() { applyQueuePreset(p.id, lastRefresh); }
					}, [p.label]);
				})).concat([
					E('a', { href: L.url('admin/network/airoha_qos/conntrack'), class: 'btn cbi-button aq-btn-sm', style: 'margin-left:auto' }, [_('Inspect Live Connections ↗')])
				]))
			]);

			/* 3. Per-App & Rule Hit Pills */
			var pills = [];
			(data.dpi_apps || []).slice(0, 24).forEach(function(a) {
				pills.push(E('span', { class: 'aq-hit-pill', title: a.app_id + ' · ' + qos.sourceLabel(a.source) + ' · ' + qos.formatBytes(a.bytes) }, [
					E('strong', {}, [a.app_name || a.app_id]),
					E('span', {}, ['→']),
					qos.queueTag(a.cos),
					E('span', { class: 'aq-pill-cnt' }, ['(' + a.hits + ')'])
				]));
			});

			var specialNft = [
				{ k: '__pure_ack', name: _('Pure TCP ACK'), cos: 6 },
				{ k: '__web_jhash', name: _('Web Multi-Queue Hash'), cos: 4 },
				{ k: '__small_pkt', name: _('Small Interactive'), cos: 6 },
				{ k: '__dscp_scrub', name: _('WAN DSCP Scrubbed'), cos: 2 }
			];
			specialNft.forEach(function(sp) {
				var r = (nft.rules || {})[sp.k];
				if (r && r.packets > 0) {
					pills.push(E('span', { class: 'aq-hit-pill' }, [
						E('strong', {}, [sp.name]),
						E('span', {}, ['→']),
						qos.queueTag(sp.cos),
						E('span', { class: 'aq-pill-cnt' }, ['(' + r.packets + 'p)'])
					]));
				}
			});

			var auditMib = data.audit_mib || {};
			var pol2Pills = [];
			if (auditMib.available && auditMib.enabled) {
				(auditMib.groups || []).filter(function(g) { return (g.total_bytes || 0) > 0; }).slice(0, 8).forEach(function(g) {
					pol2Pills.push(E('span', { class: 'aq-hit-pill', title: _('Group #%d').format(g.grp) + ' · ↑' + qos.formatBytes(g.ul_bytes || 0) + ' ↓' + qos.formatBytes(g.dl_bytes || 0) }, [
						E('span', { class: 'aq-hw-tag' }, ['DPI']),
						E('strong', {}, [_(g.label || ('#' + g.grp))]),
						E('span', { class: 'aq-pill-cnt' }, [qos.formatBytes(g.total_bytes || 0)])
					]));
				});
			}

			var pillCard = qos.card(_('Live App & Classification Hit Pills'), qos.badge(_('%d active signatures').format(pills.length), pills.length ? 'good' : ''), [
				pills.length
					? E('div', { class: 'aq-pill-cloud' }, pills)
					: E('p', { class: 'aq-note' }, [_('No L7 DPI or nftables classification hits yet. Open a game, video, or website to watch real-time per-app hits appear here.')]),
				pol2Pills.length ? E('div', { style: 'margin-top:10px;padding-top:10px;border-top:1px solid var(--aq-border)' }, [
					E('div', { style: 'display:flex;align-items:center;justify-content:space-between;flex-wrap:wrap;gap:6px;margin-bottom:4px' }, [
						E('span', { class: 'aq-note', style: 'margin:0;font-weight:600' }, [
							_('Group Meter Traffic (%s total):').format(qos.formatBytes(auditMib.total_bytes || 0))
						]),
						dpiAvail ? E('a', { href: L.url('admin/network/airoha_qos/audit'), class: 'btn cbi-button aq-btn-sm' }, [_('Open Network Behavior Audit ↗')]) : null
					]),
					E('div', { class: 'aq-pill-cloud' }, pol2Pills)
				]) : (dpiAvail ? E('div', { class: 'aq-actions-row' }, [
					E('a', { href: L.url('admin/network/airoha_qos/audit'), class: 'btn cbi-button aq-btn-sm' }, [_('Open Network Behavior Audit ↗')])
				]) : null)
			]);

			/* 4. One-Click Scenario Presets */
			var scenarios = [
				{
					id: 'gaming',
					title: _('Esports Gaming & Anti-Bloat'),
					tag: dpiAvail ? _('3-SP · DPI + Anti-BT + Elephant + ACK') : _('3-SP · ETS + Port & DNS Rules + ACK'),
					desc: dpiAvail
						? _('Prioritizes mobile/PC/console games, voice, and pure ACKs into Q6 while demoting BT/P2P & large downloads to Q0/Q1.')
						: _('Prioritizes game/voice ports, dnsmasq app domains, and pure ACKs into Q6 on Airoha QDMA 8-VoQ queues.')
				},
				{
					id: 'office',
					title: _('Remote Work & Meetings'),
					tag: dpiAvail ? _('2-SP · Voice + Remote + Web Hash') : _('2-SP · ETS + Voice/Remote & Web Hash'),
					desc: dpiAvail
						? _('Guarantees smooth video meetings, RDP/SSH, and balanced multi-tab browsing across Q4/Q3/Q2 while keeping bulk downloads in Q0.')
						: _('Guarantees smooth voice/remote ports and balanced multi-tab browsing across Q4/Q3/Q2 in pure hardware QoS mode.')
				},
				{ id: 'small_only', title: _('Lightweight Small-Packet'), tag: _('Zero DPI · Pure ACK + Small UDP'), desc: _('Minimal rule footprint: prioritizes small interactive packets and pure TCP ACKs without first-packet DPI delay.') },
				{ id: 'clear', title: _('Reset to Clean Defaults'), tag: _('Disable QoS Rules & DPI'), desc: _('Clears custom SQM rules, disables DPI delayed offload gate, and restores standard wire-speed hardware forwarding.') }
			];

			var scenarioCard = qos.card(_('One-Click Smart SQM Scenarios'), qos.badge(_('Zero Reboot'), 'good'), [
				E('div', { class: 'aq-preset-grid' }, scenarios.map(function(sc) {
					return E('div', { class: 'aq-card aq-preset-card' }, [
						E('div', { class: 'aq-card-head' }, [E('h3', {}, [sc.title])]),
						E('div', { class: 'aq-card-body' }, [
							E('p', { class: 'aq-note aq-preset-tagline' }, [sc.tag]),
							E('p', { class: 'aq-note aq-preset-desc' }, [sc.desc]),
							E('button', {
								type: 'button',
								class: 'btn cbi-button aq-preset-action' + (sc.id === 'clear' ? ' is-danger' : ''),
								disabled: !canWrite ? 'disabled' : null,
								click: function() { applyScenario(sc.id, sc.title, lastRefresh); }
							}, [sc.id === 'clear' ? _('Reset Now') : _('Apply Scenario')])
						])
					]);
				}))
			]);

			dom.content(liveMount, [
				E('div', { class: 'aq-grid' }, [dpiCard, feCard, pipeCard, arCard]),
				qCard,
				pillCard,
				scenarioCard
			]);
		}

		return qos.setupLivePage(
			_('Live Smart Hardware SQM Cockpit'),
			_('Real-time 8-VoQ ASIC telemetry, First-Packet L7 DPI (TLS SNI / OAF / Anti-BT), Elephant & PPS Guard protection, and RTT Autorate status with zero steady-state CPU overhead.'),
			liveMount,
			function(data) { renderLive(data); refreshNpuBadge(); },
			null,
			{
				statusScope: 'cockpit',
				extraControls: [
					function() { return npuBadgeMount; },
					function(refreshFn) {
						lastRefresh = refreshFn;
						if (!canWrite)
							return null;
						return E('button', {
							type: 'button',
							class: 'btn cbi-button',
							click: function() {
								qos.callResetCounters().then(function(res) {
									if (res && res.ok === false) {
										ui.addNotification(null, E('p', {}, [_('Failed: %s').format(res.error || _('Unknown error'))]), 'warning');
										return;
									}
									ui.addNotification(null, E('p', {}, [_('DPI & nftables hit counters reset.')]), 'info');
									refreshFn();
								}).catch(function(err) {
									ui.addNotification(null, E('p', {}, [_('Failed: %s').format(err && err.message ? err.message : String(err))]), 'error');
								});
							}
						}, [_('Reset Counters')]);
					}
				]
			}
		);
	}
});
